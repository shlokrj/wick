import { DEFAULT_CATALOG } from "./catalog";

export const DEMO_QUERY = DEFAULT_CATALOG.defaultQuery;

/** The stops on the depth slider. The demo has a recording of each. */
export const DEPTHS = [8, 16, 32, 64, 128, 256, 512];

/** How many candidates the engine keeps while searching (ef_search). */
export const DEPTH = { min: 8, max: 512, initial: 64 } as const;

export type SearchFilters = {
  year?: number;
  field?: string;
  source?: string;
};

export type ValidatedSearch = {
  query: string;
  topK: number;
  depth: number;
  filters: SearchFilters;
};

type Predicate = {
  field: "year" | "field" | "source";
  operator: "eq";
  value: number | string;
};

export type WickFilter = Predicate | { and: Predicate[] };

export class SearchInputError extends Error {}

export function validateSearchRequest(value: unknown): ValidatedSearch {
  if (!isObject(value)) {
    throw new SearchInputError("Request body must be an object.");
  }

  const query = typeof value.query === "string" ? value.query.trim() : "";
  if (query.length < 2 || query.length > 1_000) {
    throw new SearchInputError("Query must be between 2 and 1,000 characters.");
  }

  const topK = value.topK === undefined ? 8 : value.topK;
  if (!Number.isInteger(topK) || typeof topK !== "number" || topK < 1 || topK > 20) {
    throw new SearchInputError("topK must be an integer between 1 and 20.");
  }

  const depth = value.depth === undefined ? DEPTH.initial : value.depth;
  if (
    typeof depth !== "number" ||
    !Number.isInteger(depth) ||
    depth < DEPTH.min ||
    depth > DEPTH.max
  ) {
    throw new SearchInputError(
      `depth must be an integer between ${DEPTH.min} and ${DEPTH.max}.`,
    );
  }

  const filters = validateFilters(value.filters);
  return { query, topK, depth, filters };
}

export function buildWickFilter(filters: SearchFilters): WickFilter | undefined {
  const predicates: Predicate[] = [];
  if (filters.year !== undefined) {
    predicates.push({ field: "year", operator: "eq", value: filters.year });
  }
  if (filters.field !== undefined) {
    predicates.push({ field: "field", operator: "eq", value: filters.field });
  }
  if (filters.source !== undefined) {
    predicates.push({ field: "source", operator: "eq", value: filters.source });
  }

  if (predicates.length === 0) {
    return undefined;
  }
  return predicates.length === 1 ? predicates[0] : { and: predicates };
}

function validateFilters(value: unknown): SearchFilters {
  if (value === undefined) {
    return {};
  }
  if (!isObject(value)) {
    throw new SearchInputError("filters must be an object.");
  }

  const filters: SearchFilters = {};
  if (value.year !== undefined) {
    if (
      typeof value.year !== "number" ||
      !Number.isInteger(value.year) ||
      value.year < 1900 ||
      value.year > 2100
    ) {
      throw new SearchInputError("year must be an integer between 1900 and 2100.");
    }
    filters.year = value.year;
  }
  if (value.field !== undefined) {
    filters.field = validateFilterString(value.field, "field", 100);
  }
  if (value.source !== undefined) {
    filters.source = validateFilterString(value.source, "source", 200);
  }
  return filters;
}

function validateFilterString(value: unknown, name: string, maxLength: number): string {
  if (typeof value !== "string") {
    throw new SearchInputError(`${name} must be a string.`);
  }
  const normalized = value.trim();
  if (!normalized || normalized.length > maxLength) {
    throw new SearchInputError(`${name} must be between 1 and ${maxLength} characters.`);
  }
  return normalized;
}

function isObject(value: unknown): value is Record<string, unknown> {
  return typeof value === "object" && value !== null && !Array.isArray(value);
}
