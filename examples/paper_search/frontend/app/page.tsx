"use client";

import { FormEvent, useEffect, useRef, useState } from "react";
import type { CSSProperties } from "react";

import {
  DEFAULT_CATALOG,
  type CorpusCatalog,
} from "@/lib/catalog";
import { DEMO_QUERY } from "@/lib/search";

type Filters = {
  year: string;
  field: string;
  source: string;
};

type PaperMetadata = {
  title: string;
  abstract: string;
  authors: string[];
  year: number;
  field: string;
  source: string;
  url?: string;
};

type SearchResult = {
  rank: number;
  id: string;
  distance: number;
  similarity: number;
  metadata: PaperMetadata;
};

type SearchResponse = {
  query: string;
  filters: {
    year?: number;
    field?: string;
    source?: string;
  };
  results: SearchResult[];
  model: string;
  dimensions: number;
  timing: {
    embeddingMs: number;
    runeMs: number;
    totalMs: number;
  };
};

type StatusResponse = {
  ready: boolean;
  records: number;
  model: string | null;
  dimensions: number | null;
  catalog: CorpusCatalog;
};

const EMPTY_FILTERS: Filters = { year: "", field: "", source: "" };

export default function Home() {
  const [query, setQuery] = useState(DEMO_QUERY);
  const [catalog, setCatalog] = useState<CorpusCatalog>(DEFAULT_CATALOG);
  const [filters, setFilters] = useState<Filters>(EMPTY_FILTERS);
  const [response, setResponse] = useState<SearchResponse | null>(null);
  const [error, setError] = useState("");
  const [loading, setLoading] = useState(false);
  const initialSearch = useRef(false);

  async function runSearch(searchQuery: string, searchFilters: Filters) {
    setLoading(true);
    setError("");
    try {
      const result = await fetch("/api/search", {
        method: "POST",
        headers: { "content-type": "application/json" },
        body: JSON.stringify({
          query: searchQuery,
          topK: 8,
          filters: {
            ...(searchFilters.year ? { year: Number(searchFilters.year) } : {}),
            ...(searchFilters.field ? { field: searchFilters.field } : {}),
            ...(searchFilters.source ? { source: searchFilters.source } : {}),
          },
        }),
      });
      const body = (await result.json()) as SearchResponse | { error: string };
      if (!result.ok || "error" in body) {
        throw new Error("error" in body ? body.error : "Search failed.");
      }
      setResponse(body);
    } catch (searchError) {
      setError(searchError instanceof Error ? searchError.message : "Search failed.");
    } finally {
      setLoading(false);
    }
  }

  useEffect(() => {
    if (!initialSearch.current) {
      initialSearch.current = true;
      void initialize();
    }

    async function initialize() {
      let initialQuery = DEMO_QUERY;
      try {
        const statusResponse = await fetch("/api/status", { cache: "no-store" });
        if (statusResponse.ok) {
          const status = (await statusResponse.json()) as StatusResponse;
          setCatalog(status.catalog);
          initialQuery = status.catalog.defaultQuery;
          setQuery(initialQuery);
        }
      } catch {
        // Search below reports the actionable service error.
      }
      await runSearch(initialQuery, EMPTY_FILTERS);
    }
  }, []);

  function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    void runSearch(query, filters);
  }

  const activeFilters = response
    ? Object.entries(response.filters).map(([key, value]) => `${key}: ${value}`)
    : [];

  return (
    <main>
      <a className="skip-link" href="#search">
        Skip to search
      </a>

      <header className="site-header">
        <div className="header-inner">
          <a className="wordmark" href="#" aria-label="Rune home">
            rune
          </a>
          <nav aria-label="Primary navigation">
            <a href="#search">Search</a>
            <a href="#system">System</a>
            <a href="#benchmarks">Benchmarks</a>
          </nav>
          <a
            className="maker-link"
            href="https://shlok.fyi/"
            target="_blank"
            rel="noreferrer"
          >
            made by shlok.fyi
          </a>
        </div>
        <div className="color-rule" aria-hidden="true">
          <span />
          <span />
          <span />
          <span />
        </div>
      </header>

      <section className="intro" aria-labelledby="intro-title">
        <h1 id="intro-title">
          Find papers
          <span>by meaning.</span>
        </h1>
        <div className="intro-copy">
          <p>
            Describe a problem. Rune searches the local corpus and returns related research.
          </p>
          <p className="intro-note">
            {catalog.records.toLocaleString()} {catalog.label}{" "}
            {catalog.records === 1 ? "record" : "records"} indexed locally.
            {catalog.attributionLabel && catalog.attributionUrl ? (
              <>
                {" "}
                <a href={catalog.attributionUrl} target="_blank" rel="noreferrer">
                  {catalog.attributionLabel}
                </a>
                .
              </>
            ) : null}
          </p>
        </div>
      </section>

      <section className="search-section" id="search" aria-labelledby="search-title">
        <form onSubmit={submit}>
          <div className="search-labels">
            <label id="search-title" htmlFor="query">
              Question
            </label>
            <span id="query-help">Returns the 8 nearest records</span>
          </div>
          <div className="query-row">
            <textarea
              id="query"
              value={query}
              onChange={(event) => setQuery(event.target.value)}
              rows={2}
              minLength={2}
              maxLength={1_000}
              aria-describedby="query-help"
              placeholder="Describe the research you want to find."
            />
            <button type="submit" disabled={loading}>
              <span>{loading ? "Searching" : "Search"}</span>
              <span className={loading ? "search-mark searching" : "search-mark"} aria-hidden="true">
                {loading ? (
                  <>
                    <i />
                    <i />
                    <i />
                  </>
                ) : (
                  "→"
                )}
              </span>
            </button>
          </div>

          <div className="filters">
            <FilterSelect
              id="year"
              label="Year"
              value={filters.year}
              options={catalog.years.map(String)}
              onChange={(year) => setFilters((current) => ({ ...current, year }))}
            />
            <FilterSelect
              id="field"
              label="Field"
              value={filters.field}
              options={catalog.fields}
              onChange={(field) => setFilters((current) => ({ ...current, field }))}
            />
            <FilterSelect
              id="source"
              label="Source"
              value={filters.source}
              options={catalog.sources}
              onChange={(source) => setFilters((current) => ({ ...current, source }))}
            />
            <button
              className="clear-button"
              type="button"
              onClick={() => setFilters(EMPTY_FILTERS)}
              disabled={!filters.year && !filters.field && !filters.source}
            >
              Clear filters
            </button>
          </div>
        </form>
      </section>

      <section className="results-section" aria-labelledby="results-title" aria-busy={loading}>
        <div className="results-header">
          <div>
            <h2 id="results-title">Results</h2>
            <p aria-live="polite">{resultSummary(response, loading)}</p>
          </div>
          {response && (
            <dl className="timing">
              <Metric label="Embed" value={`${response.timing.embeddingMs.toFixed(0)} ms`} />
              <Metric label="Rune" value={`${response.timing.runeMs.toFixed(2)} ms`} />
              <Metric label="Total" value={`${response.timing.totalMs.toFixed(0)} ms`} />
            </dl>
          )}
        </div>

        {activeFilters.length > 0 && (
          <div className="active-filters">
            <strong>Filters</strong>
            <span>{activeFilters.join(" / ")}</span>
          </div>
        )}

        {error && (
          <div className="message error-message" role="alert">
            <strong>Search unavailable.</strong>
            <span>{error}</span>
          </div>
        )}

        {!error && response?.results.length === 0 && (
          <div className="message">
            No papers match the question and filters. Remove a filter and try again.
          </div>
        )}

        <ol className={loading ? "result-list loading" : "result-list"}>
          {response?.results.map((result) => (
            <li
              className={`tone-${((result.rank - 1) % 4) + 1}`}
              key={result.id}
              style={{ "--result-delay": `${Math.min(result.rank, 8) * 45}ms` } as CSSProperties}
            >
              <span className="rank">{String(result.rank).padStart(2, "0")}</span>
              <article>
                <header className="paper-heading">
                  <div>
                    <p className="paper-meta">
                      {result.metadata.field} / {result.metadata.year}
                    </p>
                    <h3>
                      {result.metadata.url ? (
                        <a href={result.metadata.url} target="_blank" rel="noreferrer">
                          {result.metadata.title}
                        </a>
                      ) : (
                        result.metadata.title
                      )}
                    </h3>
                  </div>
                  <div className="score" aria-label={`${Math.round(result.similarity * 100)}% similar`}>
                    <strong>{Math.round(result.similarity * 100)}%</strong>
                    <span className="score-track" aria-hidden="true">
                      <span style={{ width: `${Math.max(0, result.similarity) * 100}%` }} />
                    </span>
                    <small>similarity</small>
                  </div>
                </header>
                <p className="abstract">{result.metadata.abstract}</p>
                <footer>
                  <span>{result.metadata.authors.join(", ")}</span>
                  <span>{result.metadata.source}</span>
                  <span>{result.id}</span>
                </footer>
              </article>
            </li>
          ))}
        </ol>
      </section>

      <section className="system-section" id="system" aria-labelledby="system-title">
        <div className="section-intro">
          <h2 id="system-title">How search runs.</h2>
          <p>
            Text is embedded once. Rune searches the local HNSW index, applies filters, and
            returns the nearest records.
          </p>
        </div>
        <dl className="system-grid">
          <SystemFact label="Engine" value="C++20" />
          <SystemFact label="Index" value="cosine HNSW" />
          <SystemFact
            label="Embedding"
            value={response ? `${shortModel(response.model)} / ${response.dimensions}d` : "384 dimensions"}
          />
          <SystemFact
            label="Corpus"
            value={`${catalog.records.toLocaleString()} ${
              catalog.kind === "public" ? "public papers" : "original papers"
            }`}
          />
        </dl>
      </section>

      <section className="benchmark-section" id="benchmarks" aria-labelledby="benchmark-title">
        <div>
          <h2 id="benchmark-title">What Rune measures.</h2>
          <p>
            Repeatable workloads track search quality, speed, memory, storage, and recovery.
          </p>
        </div>
        <dl>
          <div>
            <dt>Correctness</dt>
            <dd>Recall@k against independent exact results</dd>
          </div>
          <div>
            <dt>Speed</dt>
            <dd>P50, P95, P99, QPS, and insert rate</dd>
          </div>
          <div>
            <dt>Cost</dt>
            <dd>Memory, disk bytes, startup, and recovery</dd>
          </div>
        </dl>
      </section>

      <footer className="site-footer">
        <a className="wordmark footer-wordmark" href="#">
          rune
        </a>
        <p>Persistent vector search in C++20.</p>
        <a className="footer-maker" href="https://shlok.fyi/" target="_blank" rel="noreferrer">
          made by shlok.fyi
        </a>
      </footer>
    </main>
  );
}

function FilterSelect({
  id,
  label,
  value,
  options,
  onChange,
}: {
  id: string;
  label: string;
  value: string;
  options: string[];
  onChange: (value: string) => void;
}) {
  return (
    <label className="filter-select" htmlFor={id}>
      <span>{label}</span>
      <select id={id} value={value} onChange={(event) => onChange(event.target.value)}>
        <option value="">Any</option>
        {options.map((option) => (
          <option value={option} key={option}>
            {option}
          </option>
        ))}
      </select>
    </label>
  );
}

function Metric({ label, value }: { label: string; value: string }) {
  return (
    <div>
      <dt>{label}</dt>
      <dd>{value}</dd>
    </div>
  );
}

function SystemFact({ label, value }: { label: string; value: string }) {
  return (
    <div>
      <dt>{label}</dt>
      <dd>{value}</dd>
    </div>
  );
}

function shortModel(model: string) {
  return model.split("/").at(-1) ?? model;
}

function resultSummary(response: SearchResponse | null, loading: boolean) {
  if (loading && !response) {
    return "Running the first search.";
  }
  if (loading) {
    return "Updating the results.";
  }
  if (!response) {
    return "Run a search to see matching papers.";
  }
  const paperLabel = response.results.length === 1 ? "paper" : "papers";
  return `${response.results.length} ${paperLabel} ranked for “${response.query}”`;
}
