import { NextResponse } from "next/server";

const EMBEDDING_URL = process.env.EMBEDDING_URL ?? "http://127.0.0.1:8000";
const RUNE_URL = process.env.RUNE_URL ?? "http://127.0.0.1:8080";

export async function GET() {
  try {
    const [runeResponse, embeddingResponse] = await Promise.all([
      fetch(`${RUNE_URL}/v1/status`, { cache: "no-store" }),
      fetch(`${EMBEDDING_URL}/health`, { cache: "no-store" }),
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
    });
  } catch {
    return NextResponse.json(
      { ready: false, records: 0, model: null, dimensions: null },
      { status: 503 },
    );
  }
}
