import { NextResponse } from "next/server";

import {
  buildWickFilter,
  SearchInputError,
  validateSearchRequest,
} from "@/lib/search";

const EMBEDDING_URL = process.env.EMBEDDING_URL ?? "http://127.0.0.1:8000";
const WICK_URL = process.env.WICK_URL ?? "http://127.0.0.1:8080";
const COLLECTION = process.env.WICK_COLLECTION ?? "papers";

type EmbeddingResponse = {
  embedding: number[];
  model: string;
  dimensions: number;
};

type WickMetadata = {
  title: string;
  abstract: string;
  authors: string[];
  year: number;
  field: string;
  source: string;
  url?: string;
};

type WickResult = {
  id: string;
  internal_id: number;
  distance: number;
  metadata: WickMetadata;
};

type WickResponse = {
  results: WickResult[];
  trace?: {
    compared: number;
    truncated: boolean;
    steps: { level: number; internal_id: number; from: number }[];
  } | null;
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

    const filter = buildWickFilter(search.filters);
    const wick = await fetchJson<WickResponse>(
      `${WICK_URL}/v1/collections/${encodeURIComponent(COLLECTION)}/search`,
      {
        method: "POST",
        headers: { "content-type": "application/json" },
        body: JSON.stringify({
          vector: embedding.embedding,
          top_k: search.topK,
          include_metadata: true,
          include_vector: false,
          include_trace: true,
          ef_search: search.depth,
          ...(filter === undefined ? {} : { filter }),
        }),
        cache: "no-store",
      },
    );

    return NextResponse.json({
      query: search.query,
      filters: search.filters,
      results: wick.results.map((result, index) => ({
        rank: index + 1,
        id: result.id,
        internalId: result.internal_id,
        distance: result.distance,
        similarity: Math.max(-1, Math.min(1, 1 - result.distance)),
        metadata: result.metadata,
      })),
      found: wick.results.map((result) => result.internal_id),
      model: embedding.model,
      dimensions: embedding.dimensions,
      trace: wick.trace
        ? {
            compared: wick.trace.compared,
            truncated: wick.trace.truncated,
            steps: wick.trace.steps.map((step) => [step.level, step.internal_id, step.from]),
          }
        : null,
      timing: {
        embeddingMs,
        wickMs: wick.search_time_ms,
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
