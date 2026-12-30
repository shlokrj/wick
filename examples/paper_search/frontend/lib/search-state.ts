import type { CorpusCatalog } from "./catalog";

export const RESULT_COUNTS = [8, 3, 12, 20] as const;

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

function isResultCount(value: number): value is (typeof RESULT_COUNTS)[number] {
  return RESULT_COUNTS.some((count) => count === value);
}
