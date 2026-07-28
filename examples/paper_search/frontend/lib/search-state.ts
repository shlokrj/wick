import type { CorpusCatalog } from "./catalog";

export const RESULT_COUNTS = [8, 3, 12, 20] as const;
export const RECENT_SEARCHES_KEY = "rune.recent-searches.v1";

export type SearchFiltersState = {
  year: string;
  field: string;
  source: string;
};

export type SearchPageState = {
  query: string;
  filters: SearchFiltersState;
  topK: number;
};

export type RecentSearch = SearchPageState & {
  savedAt: number;
};

export function parseSearchParams(
  search: string,
  catalog: CorpusCatalog,
): SearchPageState {
  const params = new URLSearchParams(search);
  const queryParam = params.get("q")?.trim() ?? "";
  const yearParam = params.get("year") ?? "";
  const fieldParam = params.get("field") ?? "";
  const sourceParam = params.get("source") ?? "";
  const countParam = Number(params.get("count"));

  return {
    query:
      queryParam.length >= 2 && queryParam.length <= 1_000
        ? queryParam
        : catalog.defaultQuery,
    filters: {
      year: catalog.years.map(String).includes(yearParam) ? yearParam : "",
      field: catalog.fields.includes(fieldParam) ? fieldParam : "",
      source: catalog.sources.includes(sourceParam) ? sourceParam : "",
    },
    topK: isResultCount(countParam) ? countParam : RESULT_COUNTS[0],
  };
}

export function serializeSearchParams(state: SearchPageState): string {
  const params = new URLSearchParams({ q: state.query.trim() });
  if (state.filters.year) {
    params.set("year", state.filters.year);
  }
  if (state.filters.field) {
    params.set("field", state.filters.field);
  }
  if (state.filters.source) {
    params.set("source", state.filters.source);
  }
  if (state.topK !== RESULT_COUNTS[0]) {
    params.set("count", String(state.topK));
  }
  return `?${params.toString()}`;
}

export function parseRecentSearches(
  value: string | null,
  catalog: CorpusCatalog,
): RecentSearch[] {
  if (!value) {
    return [];
  }

  try {
    const decoded = JSON.parse(value) as unknown;
    if (!Array.isArray(decoded)) {
      return [];
    }

    const searches: RecentSearch[] = [];
    for (const item of decoded) {
      if (!isRecord(item) || typeof item.savedAt !== "number") {
        continue;
      }
      const query = typeof item.query === "string" ? item.query.trim() : "";
      if (query.length < 2 || query.length > 1_000) {
        continue;
      }
      const params = serializeSearchParams({
        query,
        filters: {
          year: typeof item.filters?.year === "string" ? item.filters.year : "",
          field: typeof item.filters?.field === "string" ? item.filters.field : "",
          source:
            typeof item.filters?.source === "string" ? item.filters.source : "",
        },
        topK:
          typeof item.topK === "number" && isResultCount(item.topK)
            ? item.topK
            : RESULT_COUNTS[0],
      });
      searches.push({
        ...parseSearchParams(params, catalog),
        savedAt: item.savedAt,
      });
    }
    return searches.slice(0, 5);
  } catch {
    return [];
  }
}

export function addRecentSearch(
  current: RecentSearch[],
  state: SearchPageState,
  savedAt = Date.now(),
): RecentSearch[] {
  const key = serializeSearchParams(state);
  return [
    { ...state, query: state.query.trim(), savedAt },
    ...current.filter((item) => serializeSearchParams(item) !== key),
  ].slice(0, 5);
}

function isResultCount(value: number): value is (typeof RESULT_COUNTS)[number] {
  return RESULT_COUNTS.some((count) => count === value);
}

function isRecord(value: unknown): value is {
  query?: unknown;
  filters?: Record<string, unknown>;
  topK?: unknown;
  savedAt?: unknown;
} {
  return typeof value === "object" && value !== null && !Array.isArray(value);
}
