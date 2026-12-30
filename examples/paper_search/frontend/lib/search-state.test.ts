import { describe, expect, it } from "vitest";

import { DEFAULT_CATALOG } from "./catalog";
import { parseSearchParams } from "./search-state";

describe("search URL state", () => {
  it("restores a valid search and drops unknown filters", () => {
    expect(
      parseSearchParams(
        "?q=vector+recovery&year=2024&field=Unknown&source=wick+demo+proceedings&count=12",
        DEFAULT_CATALOG,
      ),
    ).toEqual({
      query: "vector recovery",
      filters: {
        year: "2024",
        field: "",
        source: "wick demo proceedings",
      },
      topK: 12,
    });
  });
});
