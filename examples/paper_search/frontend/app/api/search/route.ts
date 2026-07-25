import { NextResponse } from "next/server";

import {
  buildRuneFilter,
  SearchInputError,
  validateSearchRequest,
} from "@/lib/search";

const EMBEDDING_URL = process.env.EMBEDDING_URL ?? "http://127.0.0.1:8000";
const RUNE_URL = process.env.RUNE_URL ?? "http://127.0.0.1:8080";
const COLLECTION = process.env.RUNE_COLLECTION ?? "papers";

type EmbeddingResponse = {
  embedding: number[];
  model: string;
  dimensions: number;
};

type RuneMetadata = {
  title: string;
  abstract: string;
  authors: string[];
  year: number;
  field: string;
  source: string;
  url?: string;
};

type RuneResult = {
  id: string;
  internal_id: number;
  distance: number;
  metadata: RuneMetadata;
};

type RuneResponse = {
  results: RuneResult[];
  search_time_ms: number;
};

export async function POST(request: Request) {
  const totalStarted = performance.now();

  try {
    const search = validateSearchRequest(await request.json());
    const embeddingStarted = performance.now();
    const embedding = await fetchJson<EmbeddingResponse>(`${EMBEDDING_URL}/embed`, {
      method: "POST",
      headers: { "content-type": "application/json" },
      body: JSON.stringify({ text: search.query, input_type: "query" }),
      cache: "no-store",
    });
    const embeddingMs = performance.now() - embeddingStarted;

    const filter = buildRuneFilter(search.filters);
    const rune = await fetchJson<RuneResponse>(
      `${RUNE_URL}/v1/collections/${encodeURIComponent(COLLECTION)}/search`,
      {
        method: "POST",
        headers: { "content-type": "application/json" },
        body: JSON.stringify({
          vector: embedding.embedding,
          top_k: search.topK,
          include_metadata: true,
          include_vector: false,
          ...(filter === undefined ? {} : { filter }),
        }),
        cache: "no-store",
      },
    );

    return NextResponse.json({
      query: search.query,
      filters: search.filters,
      results: rune.results.map((result, index) => ({
        rank: index + 1,
        id: result.id,
        distance: result.distance,
        similarity: Math.max(-1, Math.min(1, 1 - result.distance)),
        metadata: result.metadata,
      })),
      model: embedding.model,
      dimensions: embedding.dimensions,
      timing: {
        embeddingMs,
        runeMs: rune.search_time_ms,
        totalMs: performance.now() - totalStarted,
      },
    });
  } catch (error) {
    if (error instanceof SearchInputError || error instanceof SyntaxError) {
      return NextResponse.json(
        { error: error instanceof SyntaxError ? "Request body must be valid JSON." : error.message },
        { status: 400 },
      );
    }

    const message = error instanceof Error ? error.message : "Search failed.";
    return NextResponse.json({ error: message }, { status: 502 });
  }
}

async function fetchJson<T>(url: string, init: RequestInit): Promise<T> {
  const response = await fetch(url, init);
  const text = await response.text();
  if (!response.ok) {
    let detail = text;
    try {
      const body = JSON.parse(text) as { error?: { message?: string }; detail?: string };
      detail = body.error?.message ?? body.detail ?? text;
    } catch {
      // Keep the upstream response text as the diagnostic.
    }
    throw new Error(`Upstream service returned ${response.status}${detail ? `: ${detail}` : ""}`);
  }
  try {
    return JSON.parse(text) as T;
  } catch {
    throw new Error("Upstream service returned invalid JSON.");
  }
}
