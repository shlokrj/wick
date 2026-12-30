import { describe, expect, it } from "vitest";

import {
  buildWickFilter,
  SearchInputError,
  validateSearchRequest,
} from "./search";

describe("validateSearchRequest", () => {
  it("normalizes a query and defaults topK", () => {
    expect(validateSearchRequest({ query: "  fish posture  " })).toEqual({
      query: "fish posture",
      topK: 8,
      depth: 64,
      filters: {},
    });
  });

  it("accepts validated corpus filter values", () => {
    expect(
      validateSearchRequest({
        query: "fish mass",
        topK: 5,
        filters: {
          year: 2024,
          field: " cs.AI ",
          source: " arXiv ",
        },
      }),
    ).toEqual({
      query: "fish mass",
      topK: 5,
      depth: 64,
      filters: {
        year: 2024,
        field: "cs.AI",
        source: "arXiv",
      },
    });
  });

  it.each([
    null,
    {},
    { query: " " },
    { query: "valid", topK: 0 },
    { query: "valid", topK: 1.5 },
    { query: "valid", depth: 4 },
    { query: "valid", depth: 513 },
    { query: "valid", depth: "64" },
    { query: "valid", filters: [] },
    { query: "valid", filters: { year: 1899 } },
    { query: "valid", filters: { field: " " } },
    { query: "valid", filters: { source: 42 } },
  ])("rejects invalid input %#", (value) => {
    expect(() => validateSearchRequest(value)).toThrow(SearchInputError);
  });
});

describe("buildWickFilter", () => {
  it("omits an empty filter", () => {
    expect(buildWickFilter({})).toBeUndefined();
  });

  it("returns a single wick predicate directly", () => {
    expect(buildWickFilter({ year: 2024 })).toEqual({
      field: "year",
      operator: "eq",
      value: 2024,
    });
  });

  it("combines multiple predicates with and", () => {
    expect(
      buildWickFilter({
        year: 2024,
        field: "Aquaculture vision",
        source: "wick demo proceedings",
      }),
    ).toEqual({
      and: [
        { field: "year", operator: "eq", value: 2024 },
        { field: "field", operator: "eq", value: "Aquaculture vision" },
        { field: "source", operator: "eq", value: "wick demo proceedings" },
      ],
    });
  });
});
