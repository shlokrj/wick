import { describe, expect, it } from "vitest";

import { HOSTED_DEMO_CATALOG, HOSTED_DEMO_RESPONSE } from "./hosted-demo";

describe("hosted demo", () => {
  it("shows a saved search from the public corpus", () => {
    expect(HOSTED_DEMO_CATALOG).toMatchObject({
      kind: "public",
      records: 100_000,
      sources: ["arXiv"],
    });
    expect(HOSTED_DEMO_RESPONSE.query).toBe(HOSTED_DEMO_CATALOG.defaultQuery);
    expect(HOSTED_DEMO_RESPONSE.results).toHaveLength(3);
  });

  it("keeps the saved results ordered by rank", () => {
    expect(HOSTED_DEMO_RESPONSE.results.map((result) => result.rank)).toEqual([1, 2, 3]);
    expect(HOSTED_DEMO_RESPONSE.results[0]?.metadata.url).toBe(
      "https://arxiv.org/abs/2604.25639",
    );
  });
});
