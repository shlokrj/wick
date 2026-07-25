export const DEMO_QUERY =
  "How does animal orientation affect image-based weight estimation?";

export const YEARS = [2025, 2024, 2023, 2022, 2021, 2020] as const;

export const FIELDS = [
  "Animal biomechanics",
  "Aquaculture behavior",
  "Aquaculture vision",
  "Computational biology",
  "Database systems",
  "Information retrieval",
  "Marine ecology",
  "Medical imaging",
  "Precision livestock",
  "Remote sensing",
  "Robotics",
  "Urban computing",
] as const;

export const SOURCES = [
  "Applied ecology archive",
  "Civic data review",
  "Clinical AI notes",
  "Coastal methods journal",
  "Comparative motion reports",
  "Earth data letters",
  "Embodied systems workshop",
  "Marine imaging notes",
  "Molecular systems preprints",
  "Rune demo proceedings",
  "Systems research exchange",
] as const;

export type SearchFilters = {
  year?: number;
  field?: string;
  source?: string;
};

export type ValidatedSearch = {
  query: string;
  topK: number;
  filters: SearchFilters;
};

type Predicate = {
  field: "year" | "field" | "source";
  operator: "eq";
  value: number | string;
};

export type RuneFilter = Predicate | { and: Predicate[] };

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

  const filters = validateFilters(value.filters);
  return { query, topK, filters };
}

export function buildRuneFilter(filters: SearchFilters): RuneFilter | undefined {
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
      !YEARS.includes(value.year as (typeof YEARS)[number])
    ) {
      throw new SearchInputError("year is not in the demo corpus.");
    }
    filters.year = value.year;
  }
  if (value.field !== undefined) {
    if (
      typeof value.field !== "string" ||
      !FIELDS.includes(value.field as (typeof FIELDS)[number])
    ) {
      throw new SearchInputError("field is not in the demo corpus.");
    }
    filters.field = value.field;
  }
  if (value.source !== undefined) {
    if (
      typeof value.source !== "string" ||
      !SOURCES.includes(value.source as (typeof SOURCES)[number])
    ) {
      throw new SearchInputError("source is not in the demo corpus.");
    }
    filters.source = value.source;
  }
  return filters;
}

function isObject(value: unknown): value is Record<string, unknown> {
  return typeof value === "object" && value !== null && !Array.isArray(value);
}
