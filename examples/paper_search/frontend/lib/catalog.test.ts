import { describe, expect, it } from "vitest";

import { parseCatalogDocument } from "./catalog";

describe("parseCatalogDocument", () => {
  it("maps a public catalog into the browser shape", () => {
    expect(
      parseCatalogDocument({
        schema_version: 1,
        kind: "public",
        label: "public arXiv computer science",
        records: 100_000,
        years: [2026, 2025],
        fields: ["cs.AI", "cs.IR"],
        sources: ["arXiv"],
        default_query: "semantic research retrieval",
        attribution_label: "Paper metadata from arXiv",
        attribution_url: "https://arxiv.org/",
        license_label: "CC0 metadata",
        license_url: "https://info.arxiv.org/help/api/tou.html",
        generated_at: "2026-07-25T12:00:00Z",
      }),
    ).toMatchObject({
      kind: "public",
      records: 100_000,
      defaultQuery: "semantic research retrieval",
      attributionLabel: "Paper metadata from arXiv",
    });
  });

  it("rejects a catalog with no filter values", () => {
    expect(() =>
      parseCatalogDocument({
        schema_version: 1,
        kind: "public",
        label: "papers",
        records: 2,
        years: [],
        fields: [],
        sources: [],
        default_query: "papers",
      }),
    ).toThrow("years must be a non-empty array");
  });
});
