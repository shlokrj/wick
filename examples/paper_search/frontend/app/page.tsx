"use client";

import { FormEvent, useEffect, useRef, useState } from "react";

import { DEMO_QUERY, FIELDS, SOURCES, YEARS } from "@/lib/search";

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

type Status = {
  ready: boolean;
  records: number;
  model: string | null;
  dimensions: number | null;
};

const EMPTY_FILTERS: Filters = { year: "", field: "", source: "" };

export default function Home() {
  const [query, setQuery] = useState(DEMO_QUERY);
  const [filters, setFilters] = useState<Filters>(EMPTY_FILTERS);
  const [response, setResponse] = useState<SearchResponse | null>(null);
  const [status, setStatus] = useState<Status | null>(null);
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
    void fetch("/api/status", { cache: "no-store" })
      .then(async (result) => {
        const body = (await result.json()) as Status;
        setStatus(body);
      })
      .catch(() => setStatus({ ready: false, records: 0, model: null, dimensions: null }));

    if (!initialSearch.current) {
      initialSearch.current = true;
      void runSearch(DEMO_QUERY, EMPTY_FILTERS);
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
      <header className="masthead">
        <a className="brand" href="#" aria-label="Rune paper search home">
          <span className="brand-mark">R</span>
          <span>
            <strong>rune</strong>
            <small>paper search</small>
          </span>
        </a>
        <div className="engine-state" aria-live="polite">
          <span className={status?.ready ? "status-dot ready" : "status-dot"} />
          <span>{status?.ready ? "engine online" : status ? "engine unavailable" : "checking"}</span>
          <span className="state-detail">
            {status?.ready ? `${status.records} vectors · ${status.dimensions}d` : "local stack"}
          </span>
        </div>
      </header>

      <section className="hero">
        <p className="eyebrow">Natural-language retrieval / powered by Rune</p>
        <h1>Ask the literature a better question.</h1>
        <p className="hero-copy">
          A focused semantic-search demo over an original research corpus. Embeddings find the
          meaning; Rune ranks and filters the records.
        </p>

        <form className="search-shell" onSubmit={submit}>
          <label htmlFor="query">Research question</label>
          <div className="query-row">
            <textarea
              id="query"
              value={query}
              onChange={(event) => setQuery(event.target.value)}
              rows={2}
              minLength={2}
              maxLength={1_000}
              placeholder="Describe the idea you want to find…"
            />
            <button type="submit" disabled={loading}>
              <span>{loading ? "Searching" : "Search"}</span>
              <span aria-hidden="true">{loading ? "···" : "↗"}</span>
            </button>
          </div>

          <div className="filters">
            <FilterSelect
              label="Year"
              value={filters.year}
              options={YEARS.map(String)}
              onChange={(year) => setFilters((current) => ({ ...current, year }))}
            />
            <FilterSelect
              label="Field"
              value={filters.field}
              options={[...FIELDS]}
              onChange={(field) => setFilters((current) => ({ ...current, field }))}
            />
            <FilterSelect
              label="Source"
              value={filters.source}
              options={[...SOURCES]}
              onChange={(source) => setFilters((current) => ({ ...current, source }))}
            />
            <button
              className="clear-button"
              type="button"
              onClick={() => setFilters(EMPTY_FILTERS)}
              disabled={!filters.year && !filters.field && !filters.source}
            >
              clear filters
            </button>
          </div>
        </form>
      </section>

      <section className="workspace">
        <aside className="run-notes">
          <p className="section-label">Retrieval run</p>
          {response ? (
            <>
              <Metric label="total" value={`${response.timing.totalMs.toFixed(0)} ms`} />
              <Metric label="embedding" value={`${response.timing.embeddingMs.toFixed(0)} ms`} />
              <Metric label="Rune search" value={`${response.timing.runeMs.toFixed(2)} ms`} accent />
              <div className="run-facts">
                <p>
                  <span>index</span>
                  <strong>cosine HNSW</strong>
                </p>
                <p>
                  <span>model</span>
                  <strong>{shortModel(response.model)}</strong>
                </p>
                <p>
                  <span>dimensions</span>
                  <strong>{response.dimensions}</strong>
                </p>
              </div>
            </>
          ) : (
            <p className="muted">Run a search to inspect the retrieval path.</p>
          )}
          <div className="pipeline">
            <span>question</span>
            <i />
            <span>embedding</span>
            <i />
            <span>Rune</span>
            <i />
            <span>ranked records</span>
          </div>
        </aside>

        <div className="results">
          <div className="results-heading">
            <div>
              <p className="section-label">Semantic matches</p>
              <h2>{loading ? "Searching the vector space…" : resultHeading(response)}</h2>
            </div>
            {activeFilters.length > 0 && (
              <div className="active-filters">
                {activeFilters.map((filter) => (
                  <span key={filter}>{filter}</span>
                ))}
              </div>
            )}
          </div>

          {error && (
            <div className="error-message" role="alert">
              <strong>Search unavailable.</strong> {error}
            </div>
          )}

          {!error && response?.results.length === 0 && (
            <div className="empty-message">
              No records match both that meaning and those filters. Widen a filter and try again.
            </div>
          )}

          <ol className={loading ? "result-list loading" : "result-list"}>
            {response?.results.map((result) => (
              <li key={result.id}>
                <div className="rank">{String(result.rank).padStart(2, "0")}</div>
                <article>
                  <div className="paper-heading">
                    <div>
                      <p className="paper-kicker">
                        {result.metadata.field} / {result.metadata.year}
                      </p>
                      <h3>{result.metadata.title}</h3>
                    </div>
                    <div className="score">
                      <strong>{Math.round(result.similarity * 100)}%</strong>
                      <span>similarity</span>
                    </div>
                  </div>
                  <p className="abstract">{result.metadata.abstract}</p>
                  <footer>
                    <span>{result.metadata.authors.join(", ")}</span>
                    <span>{result.metadata.source}</span>
                    <code>{result.id}</code>
                  </footer>
                </article>
              </li>
            ))}
          </ol>
        </div>
      </section>

      <footer className="page-footer">
        <span>Rune / persistent vector search in C++20</span>
        <span>18 synthetic papers · local data only</span>
      </footer>
    </main>
  );
}

function FilterSelect({
  label,
  value,
  options,
  onChange,
}: {
  label: string;
  value: string;
  options: string[];
  onChange: (value: string) => void;
}) {
  return (
    <label className="filter-select">
      <span>{label}</span>
      <select value={value} onChange={(event) => onChange(event.target.value)}>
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

function Metric({ label, value, accent = false }: { label: string; value: string; accent?: boolean }) {
  return (
    <div className={accent ? "metric accent" : "metric"}>
      <span>{label}</span>
      <strong>{value}</strong>
    </div>
  );
}

function shortModel(model: string) {
  return model.split("/").at(-1) ?? model;
}

function resultHeading(response: SearchResponse | null) {
  if (!response) {
    return "Preparing the first query";
  }
  return `${response.results.length} ${response.results.length === 1 ? "paper" : "papers"} ranked by Rune`;
}
