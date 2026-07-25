import { readFile } from "node:fs/promises";

import { NextResponse } from "next/server";

import {
  DEFAULT_CATALOG,
  parseCatalogDocument,
  type CorpusCatalog,
} from "@/lib/catalog";

const EMBEDDING_URL = process.env.EMBEDDING_URL ?? "http://127.0.0.1:8000";
const RUNE_URL = process.env.RUNE_URL ?? "http://127.0.0.1:8080";
const CATALOG_PATH = process.env.PAPER_CATALOG_PATH;

export async function GET() {
  try {
    const [runeResponse, embeddingResponse, catalog] = await Promise.all([
      fetch(`${RUNE_URL}/v1/status`, { cache: "no-store" }),
      fetch(`${EMBEDDING_URL}/health`, { cache: "no-store" }),
      loadCatalog(),
    ]);

    if (!runeResponse.ok || !embeddingResponse.ok) {
      throw new Error("A demo service is not ready.");
    }

    const [rune, embedding] = (await Promise.all([
      runeResponse.json(),
      embeddingResponse.json(),
    ])) as [
      { status: string; active_records: number },
      { status: string; model: string; dimensions: number },
    ];

    return NextResponse.json({
      ready: rune.status === "ready" && embedding.status === "ok",
      records: rune.active_records,
      model: embedding.model,
      dimensions: embedding.dimensions,
      catalog: {
        ...catalog,
        records: rune.active_records,
      },
    });
  } catch {
    return NextResponse.json(
      {
        ready: false,
        records: 0,
        model: null,
        dimensions: null,
        catalog: { ...DEFAULT_CATALOG, records: 0 },
      },
      { status: 503 },
    );
  }
}

async function loadCatalog(): Promise<CorpusCatalog> {
  if (!CATALOG_PATH) {
    return DEFAULT_CATALOG;
  }
  const content = await readFile(CATALOG_PATH, "utf-8");
  return parseCatalogDocument(JSON.parse(content) as unknown);
}
