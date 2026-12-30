import type { CorpusCatalog } from "./catalog";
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
  /** Position in the collection. Missing in saved results. */
  internalId?: number;
  distance: number;
  similarity: number;
  metadata: PaperMetadata;
};

export type SearchResponse = {
  query: string;
  filters: {
    year?: number;
    field?: string;
    source?: string;
  };
  results: SearchResult[];
  model: string;
  dimensions: number;
  /** The papers the engine visited. Null when it cannot report them. */
  trace?: SearchTrace | null;
  timing: {
    embeddingMs: number;
    wickMs: number;
    totalMs: number;
  };
};

export const HOSTED_DEMO_CATALOG: CorpusCatalog = {
  kind: "public",
  label: "public arXiv computer science",
  records: 100_000,
  years: [2026],
  fields: ["cs.AI", "cs.CL", "cs.CY"],
  sources: ["arXiv"],
  defaultQuery: "How do language models retrieve and reason over scientific knowledge?",
  attributionLabel: "Paper metadata from arXiv",
  attributionUrl: "https://arxiv.org/",
  licenseLabel: "CC0 metadata",
  licenseUrl: "https://info.arxiv.org/help/api/tou.html",
  generatedAt: "2026-07-25T22:09:20Z",
};

export const HOSTED_DEMO_RESPONSE: SearchResponse = {
  query: HOSTED_DEMO_CATALOG.defaultQuery,
  filters: {},
  model: "sentence-transformers/all-MiniLM-L6-v2",
  dimensions: 384,
  timing: {
    embeddingMs: 546,
    wickMs: 7.22,
    totalMs: 556,
  },
  results: [
    {
      rank: 1,
      id: "arxiv-2604.25639",
      distance: 0.38635435980022936,
      similarity: 0.6136456401997706,
      metadata: {
        abstract:
          "This study examines whether large language models can reliably answer scientific questions and demonstrates how easily they can be influenced by fringe scientific material. The altered models produced fluent answers that contradicted scientific consensus and were difficult for non-experts to detect as misleading. The results show that language models are vulnerable to manipulation and cannot replace expert judgment.",
        authors: [
          "Harry Collins",
          "Hartmut Grote",
          "Paul Newbury",
          "Patrick Sutton",
          "Simon Thorne",
        ],
        field: "cs.CY",
        source: "arXiv",
        title: "Large language models eroding science understanding: an experimental study",
        url: "https://arxiv.org/abs/2604.25639",
        year: 2026,
      },
    },
    {
      rank: 2,
      id: "arxiv-2603.23543",
      distance: 0.3935237369193796,
      similarity: 0.6064762630806204,
      metadata: {
        abstract:
          "This paper compares how people and large language models build scientific knowledge. It argues that early scientific understanding is shaped by tacit knowledge and closed expert discourse that language models cannot access. The authors examine how changes in written discourse can make language model answers appear to improve without establishing new reasoning ability.",
        authors: ["Harry Collins", "Simon Thorne"],
        field: "cs.AI",
        source: "arXiv",
        title: "Large Language Models and Scientific Discourse: Where's the Intelligence?",
        url: "https://arxiv.org/abs/2603.23543",
        year: 2026,
      },
    },
    {
      rank: 3,
      id: "arxiv-2603.26539",
      distance: 0.39727957411954684,
      similarity: 0.6027204258804532,
      metadata: {
        abstract:
          "This paper examines how restrictions on model construction and deployment affect the scientific inferences researchers can draw. The authors argue that closed models are generally unsuitable for scientific purposes, then outline ways to identify and mitigate threats to reliable inference when models are used in research.",
        authors: [
          "James A. Michaelov",
          "Catherine Arnett",
          "Tyler A. Chang",
          "Pamela D. Rivière",
          "Samuel M. Taylor",
          "Cameron R. Jones",
          "Sean Trott",
          "Roger P. Levy",
          "Benjamin K. Bergen",
          "Micah Altman",
        ],
        field: "cs.CL",
        source: "arXiv",
        title: "How Open Must Language Models be to Enable Reliable Scientific Inference?",
        url: "https://arxiv.org/abs/2603.26539",
        year: 2026,
      },
    },
  ],
};
