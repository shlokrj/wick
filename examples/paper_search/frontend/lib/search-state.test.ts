import { describe, expect, it } from "vitest";

import { DEFAULT_CATALOG } from "./catalog";
import {
  addRecentSearch,
  parseRecentSearches,
  parseSearchParams,
  serializeSearchParams,
  type RecentSearch,
} from "./search-state";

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

  it("serializes only active non-default controls", () => {
    expect(
      serializeSearchParams({
        query: "  vector recovery  ",
        filters: { year: "", field: "Database systems", source: "" },
        topK: 8,
      }),
    ).toBe("?q=vector+recovery&field=Database+systems");
  });
});

describe("recent searches", () => {
  it("keeps the newest unique searches and caps the history", () => {
    let searches: RecentSearch[] = [];
    for (let index = 0; index < 7; index += 1) {
      searches = addRecentSearch(
        searches,
        {
          query: `query ${index}`,
          filters: { year: "", field: "", source: "" },
          topK: 8,
        },
        index,
      );
    }

    expect(searches).toHaveLength(5);
    expect(searches.map((item) => item.query)).toEqual([
      "query 6",
      "query 5",
      "query 4",
      "query 3",
      "query 2",
    ]);
  });

  it("reads only valid device history entries", () => {
    const searches = parseRecentSearches(
      JSON.stringify([
        {
          query: "database recovery",
          filters: { year: "2024", field: "Unknown", source: "" },
          topK: 20,
          savedAt: 42,
        },
        { query: " ", filters: {}, topK: 8, savedAt: 12 },
      ]),
      DEFAULT_CATALOG,
    );

    expect(searches).toEqual([
      {
        query: "database recovery",
        filters: { year: "2024", field: "", source: "" },
        topK: 20,
        savedAt: 42,
      },
    ]);
  });
});
