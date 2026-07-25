import { describe, expect, it } from "vitest";

import {
  buildRuneFilter,
  SearchInputError,
  validateSearchRequest,
} from "./search";

describe("validateSearchRequest", () => {
  it("normalizes a query and defaults topK", () => {
    expect(validateSearchRequest({ query: "  fish posture  " })).toEqual({
      query: "fish posture",
      topK: 8,
      filters: {},
    });
  });

  it("accepts corpus filter values", () => {
    expect(
      validateSearchRequest({
        query: "fish mass",
        topK: 5,
        filters: {
          year: 2024,
          field: "Aquaculture vision",
          source: "Rune demo proceedings",
        },
      }),
    ).toEqual({
      query: "fish mass",
      topK: 5,
      filters: {
        year: 2024,
        field: "Aquaculture vision",
        source: "Rune demo proceedings",
      },
    });
  });

  it.each([
    null,
    {},
    { query: " " },
    { query: "valid", topK: 0 },
    { query: "valid", topK: 1.5 },
    { query: "valid", filters: [] },
    { query: "valid", filters: { year: 1999 } },
    { query: "valid", filters: { field: "Unknown" } },
  ])("rejects invalid input %#", (value) => {
    expect(() => validateSearchRequest(value)).toThrow(SearchInputError);
  });
});

describe("buildRuneFilter", () => {
  it("omits an empty filter", () => {
    expect(buildRuneFilter({})).toBeUndefined();
  });

  it("returns a single Rune predicate directly", () => {
    expect(buildRuneFilter({ year: 2024 })).toEqual({
      field: "year",
      operator: "eq",
      value: 2024,
    });
  });

  it("combines multiple predicates with and", () => {
    expect(
      buildRuneFilter({
        year: 2024,
        field: "Aquaculture vision",
        source: "Rune demo proceedings",
      }),
    ).toEqual({
      and: [
        { field: "year", operator: "eq", value: 2024 },
        { field: "field", operator: "eq", value: "Aquaculture vision" },
        { field: "source", operator: "eq", value: "Rune demo proceedings" },
      ],
    });
  });
});
