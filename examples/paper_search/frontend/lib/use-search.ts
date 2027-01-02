"use client";

import { useEffect, useState } from "react";

import type { CorpusCatalog } from "./catalog";
import { loadRecorded, RECORDED } from "./recorded";
import { DEPTH } from "./search";
import { parseSearchParams } from "./search-state";
import type { SearchResponse } from "./types";

type Found = { key: string; response: SearchResponse | null; error: string };

/** The public site has no engine behind it, so it does not look for one. */
const ALWAYS_DEMO = process.env.NEXT_PUBLIC_DEMO === "1";
const DEFAULT_QUESTION = "How do language models retrieve and reason over scientific knowledge?";

let catalogReply: Promise<CorpusCatalog | null> | null = null;

/** The live collection, or null when this page is a demo. */
export async function loadCatalog(): Promise<CorpusCatalog | null> {
  if (ALWAYS_DEMO) {
    return null;
  }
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
  const [demo, setDemo] = useState(ALWAYS_DEMO);
  const [found, setFound] = useState<Found | null>(null);
  const key = params === null ? null : `${params} ${depth} ${attempt}`;

  useEffect(() => {
    const stop = new AbortController();
    async function run() {
      const active = await loadCatalog();
      if (stop.signal.aborted) {
        return;
      }
      setCatalog(active);
      setDemo(!active);
      if (params === null || key === null) {
        return;
      }
      try {
        const response = active
          ? await search(params, active, depth, stop.signal)
          : await loadRecorded(
              new URLSearchParams(params).get("q")?.trim() || DEFAULT_QUESTION,
              depth,
              stop.signal,
            );
        setFound({ key, response, error: "" });
      } catch (reason) {
        if (!stop.signal.aborted) {
          const error = reason instanceof Error ? reason.message : "The search did not finish.";
          setFound({ key, response: null, error });
        }
      }
    }
    void run();
    return () => stop.abort();
  }, [params, depth, key]);

  return {
    catalog,
    /** True when results are recorded rather than live. */
    demo,
    records: catalog?.records ?? RECORDED.records,
    response: found?.response ?? null,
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
