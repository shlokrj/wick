import type { SearchTrace } from "./search-path";

export type PaperMetadata = {
  title: string;
  abstract: string;
  authors: string[];
  year: number;
  field: string;
  source: string;
  url?: string;
};

export type SearchResult = {
  rank: number;
  id: string;
  /** Position in the collection. */
  internalId: number;
  distance: number;
  similarity: number;
  metadata: PaperMetadata;
};

export type SearchResponse = {
  query: string;
  filters: { year?: number; field?: string; source?: string };
  results: SearchResult[];
  /** Where the results sit in the collection, nearest first. */
  found: number[];
  model: string;
  dimensions: number;
  /** The papers the engine visited. Null when it cannot report them. */
  trace?: SearchTrace | null;
  timing: { embeddingMs: number; wickMs: number; totalMs: number };
};
