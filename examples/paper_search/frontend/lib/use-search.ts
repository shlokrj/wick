"use client";

import { useEffect, useState } from "react";

import type { CorpusCatalog } from "./catalog";
import { HOSTED_DEMO_RESPONSE, type SearchResponse } from "./hosted-demo";
import { DEPTH } from "./search";
import { parseSearchParams } from "./search-state";

type Found = {
  key: string;
  response: SearchResponse | null;
  /** True when live search is off and the response is the saved one. */
  saved: boolean;
  error: string;
};

let catalogReply: Promise<CorpusCatalog | null> | null = null;

/** The live collection, or null when the services are not running. */
export async function loadCatalog(): Promise<CorpusCatalog | null> {
  catalogReply ??= fetchCatalog();
  const catalog = await catalogReply;
  if (!catalog) {
    catalogReply = null; // Look again next time.
  }
  return catalog;
}

/** Runs the search in the address. Pass null to wait. Changing `attempt` runs it again. */
export function useSearch(params: string | null, depth: number = DEPTH.initial, attempt = 0) {
  const [catalog, setCatalog] = useState<CorpusCatalog | null>(null);
  const [found, setFound] = useState<Found | null>(null);
  const key = params === null ? null : `${params} ${depth} ${attempt}`;

  useEffect(() => {
    if (params === null || key === null) {
      return;
    }
    const stop = new AbortController();
    async function run(address: string, id: string) {
      const active = await loadCatalog();
      if (stop.signal.aborted) {
        return;
      }
      if (!active) {
        setFound({ key: id, response: HOSTED_DEMO_RESPONSE, saved: true, error: "" });
        return;
      }
      setCatalog(active);
      try {
        const response = await search(address, active, depth, stop.signal);
        setFound({ key: id, response, saved: false, error: "" });
      } catch (reason) {
        if (!stop.signal.aborted) {
          const error = reason instanceof Error ? reason.message : "The search did not finish.";
          setFound({ key: id, response: null, saved: false, error });
        }
      }
    }
    void run(params, key);
    return () => stop.abort();
  }, [params, depth, key]);

  return {
    catalog,
    response: found?.response ?? null,
    saved: found?.saved ?? false,
    error: found?.error ?? "",
    loading: key !== null && found?.key !== key,
  };
}

async function search(
  params: string,
  catalog: CorpusCatalog,
  depth: number,
  signal: AbortSignal,
): Promise<SearchResponse> {
  const { query, topK, filters } = parseSearchParams(params, catalog);
  const { year, field, source } = filters;
  const reply = await fetch("/api/search", {
    method: "POST",
    headers: { "content-type": "application/json" },
    body: JSON.stringify({
      query,
      topK,
      depth,
      filters: {
        ...(year ? { year: Number(year) } : {}),
        ...(field ? { field } : {}),
        ...(source ? { source } : {}),
      },
    }),
    signal,
  });
  const body = (await reply.json()) as SearchResponse | { error: string };
  if (!reply.ok || "error" in body) {
    throw new Error("error" in body ? body.error : "The search did not finish.");
  }
  return body;
}

async function fetchCatalog(): Promise<CorpusCatalog | null> {
  try {
    const reply = await fetch("/api/status", { cache: "no-store" });
    const body = (await reply.json()) as { ready: boolean; catalog: CorpusCatalog };
    return reply.ok && body.ready ? body.catalog : null;
  } catch {
    return null;
  }
}
