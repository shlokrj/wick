"use client";

import dynamic from "next/dynamic";
import { FormEvent, useEffect, useRef, useState } from "react";
import type { CSSProperties } from "react";

import { Loader } from "@/components/motion/loader";
import {
  DEFAULT_CATALOG,
  type CorpusCatalog,
} from "@/lib/catalog";
import {
  HOSTED_DEMO_CATALOG,
  HOSTED_DEMO_RESPONSE,
  type SearchResponse,
} from "@/lib/hosted-demo";
import { DEMO_QUERY } from "@/lib/search";
import {
  addRecentSearch,
  parseRecentSearches,
  parseSearchParams,
  RECENT_SEARCHES_KEY,
  RESULT_COUNTS,
  serializeSearchParams,
  type RecentSearch,
  type SearchFiltersState,
} from "@/lib/search-state";

const Droplets = dynamic(
  () => import("@/components/canvasui/Droplets").then((module) => module.Droplets),
  { ssr: false },
);

type StatusResponse = {
  ready: boolean;
  records: number;
  model: string | null;
  dimensions: number | null;
  catalog: CorpusCatalog;
};

const EMPTY_FILTERS: SearchFiltersState = { year: "", field: "", source: "" };

export default function Home() {
  const [query, setQuery] = useState(DEMO_QUERY);
  const [catalog, setCatalog] = useState<CorpusCatalog>(DEFAULT_CATALOG);
  const [filters, setFilters] = useState<SearchFiltersState>(EMPTY_FILTERS);
  const [topK, setTopK] = useState<(typeof RESULT_COUNTS)[number]>(RESULT_COUNTS[0]);
  const [recentSearches, setRecentSearches] = useState<RecentSearch[]>([]);
  const [response, setResponse] = useState<SearchResponse | null>(null);
  const [error, setError] = useState("");
  const [loading, setLoading] = useState(false);
  const [hostedDemo, setHostedDemo] = useState(false);
  const [copyLabel, setCopyLabel] = useState("Copy search link");
  const initialSearch = useRef(false);

  function showHostedDemo() {
    setHostedDemo(true);
    setCatalog(HOSTED_DEMO_CATALOG);
    setQuery(HOSTED_DEMO_RESPONSE.query);
    setFilters(EMPTY_FILTERS);
    setTopK(3);
    setRecentSearches([]);
    setResponse(HOSTED_DEMO_RESPONSE);
    setError("");
    setLoading(false);
  }

  async function runSearch(
    searchQuery: string,
    searchFilters: SearchFiltersState,
    resultCount: number,
  ) {
    if (hostedDemo) {
      showHostedDemo();
      return;
    }

    setLoading(true);
    setError("");
    setCopyLabel("Copy search link");
    try {
      const result = await fetch("/api/search", {
        method: "POST",
        headers: { "content-type": "application/json" },
        body: JSON.stringify({
          query: searchQuery,
          topK: resultCount,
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

      const pageState = {
        query: searchQuery.trim(),
        filters: searchFilters,
        topK: resultCount,
      };
      window.history.replaceState(null, "", serializeSearchParams(pageState));
      setRecentSearches((current) => {
        const next = addRecentSearch(current, pageState);
        window.localStorage.setItem(RECENT_SEARCHES_KEY, JSON.stringify(next));
        return next;
      });
    } catch {
      showHostedDemo();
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
      let activeCatalog = DEFAULT_CATALOG;
      let serviceReady = false;
      try {
        const statusResponse = await fetch("/api/status", { cache: "no-store" });
        if (statusResponse.ok) {
          const status = (await statusResponse.json()) as StatusResponse;
          activeCatalog = status.catalog;
          setCatalog(status.catalog);
          serviceReady = status.ready;
        }
      } catch {
        // The hosted preview renders a saved local search instead.
      }

      if (!serviceReady) {
        showHostedDemo();
        return;
      }

      const initial = parseSearchParams(window.location.search, activeCatalog);
      setQuery(initial.query);
      setFilters(initial.filters);
      setTopK(initial.topK as (typeof RESULT_COUNTS)[number]);
      setRecentSearches(
        parseRecentSearches(
          window.localStorage.getItem(RECENT_SEARCHES_KEY),
          activeCatalog,
        ),
      );
      await runSearch(initial.query, initial.filters, initial.topK);
    }
  }, []);

  function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    void runSearch(query, filters, topK);
  }

  function selectRecentSearch(search: RecentSearch) {
    setQuery(search.query);
    setFilters(search.filters);
    setTopK(search.topK as (typeof RESULT_COUNTS)[number]);
    void runSearch(search.query, search.filters, search.topK);
  }

  async function copySearchLink() {
    try {
      await navigator.clipboard.writeText(window.location.href);
      setCopyLabel("Copied");
    } catch {
      setCopyLabel("Copy failed");
    }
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
          <a className="wordmark" href="#" aria-label="wick home">
            <span>wick</span>
          </a>
          <nav aria-label="Primary navigation">
            <a href="#search">Search</a>
            <a href="#system">How it works</a>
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
      </header>

      <section className="hero-shell" aria-labelledby="intro-title">
        <Droplets
          className="rain-window"
          intensity={0.62}
          speed={0.7}
          scale={0.55}
          dropWidth={0.75}
          dropLength={1.35}
          refraction={0.12}
          blur={0.7}
          vignette={0.38}
          fallSpeed={0.72}
          staticDrops={0.3}
          interactionRadius={0.12}
          interactionStrength={0.72}
          interactionDistortion={1.2}
          tint={[0.28, 0.34, 0.46]}
          tintStrength={0.07}
        >
          <div className="weather-scene">
            <div className="window-frame" aria-hidden="true">
              <span />
              <span />
            </div>
            <div className="city" aria-hidden="true">
              <i />
              <i />
              <i />
              <i />
              <i />
              <i />
              <i />
            </div>
            <div className="city-lights" aria-hidden="true">
              <i />
              <i />
              <i />
              <i />
              <i />
            </div>
            <div className="hero-content">
              <h1 id="intro-title">
                Find the paper
                <span>you mean.</span>
              </h1>
              <div className="hero-copy">
                <p>
                  wick is a lightweight vector database for fast similarity
                  search. Describe an idea and find the closest papers.
                </p>
                <a href="#search">Start searching</a>
              </div>
            </div>
            <p className="corpus-line">
              {hostedDemo ? "Demo only. Saved local search across " : ""}
              {catalog.records.toLocaleString()} {catalog.label} records
              {hostedDemo ? " shown below" : " ready"}
              {catalog.attributionLabel && catalog.attributionUrl ? (
                <>
                  {" "}
                  from{" "}
                  <a href={catalog.attributionUrl} target="_blank" rel="noreferrer">
                    arXiv
                  </a>
                </>
              ) : null}
            </p>
          </div>
        </Droplets>
      </section>

      <section className="search-deck" id="search" aria-labelledby="search-title">
        <form className="search-workspace" onSubmit={submit}>
          <div className="search-heading">
            <div>
              <h2 id="search-title">Search papers</h2>
              <p>Use a question, problem, or short description.</p>
            </div>
            {hostedDemo ? (
              <div className="hosted-demo-notice" role="status">
                <strong>Demo only. Live search is not running here.</strong>
                <p>
                  This page shows a saved result from the working local build. It cannot
                  search new questions.
                </p>
              </div>
            ) : null}
          </div>

          <div className="query-row">
            <label htmlFor="query">
              {hostedDemo ? "Saved research question" : "What are you researching?"}
            </label>
            <textarea
              id="query"
              value={query}
              onChange={(event) => setQuery(event.target.value)}
              rows={3}
              minLength={2}
              maxLength={1_000}
              placeholder="Describe the research you want to find."
              readOnly={hostedDemo}
            />
            <button
              type="submit"
              className={hostedDemo ? "saved-run" : undefined}
              disabled={loading || hostedDemo}
            >
              <span>
                {loading ? "Searching" : hostedDemo ? "Saved local run" : "Search papers"}
              </span>
              {loading ? (
                <Loader label="Searching papers" size={18} />
              ) : !hostedDemo ? (
                <span className="button-arrow" aria-hidden="true">
                  ↗
                </span>
              ) : null}
            </button>
          </div>

          <div className="filters" aria-label="Search filters">
            <FilterSelect
              id="year"
              label="Year"
              value={filters.year}
              options={catalog.years.map(String)}
              disabled={hostedDemo}
              onChange={(year) => setFilters((current) => ({ ...current, year }))}
            />
            <FilterSelect
              id="field"
              label="Field"
              value={filters.field}
              options={catalog.fields}
              disabled={hostedDemo}
              onChange={(field) => setFilters((current) => ({ ...current, field }))}
            />
            <FilterSelect
              id="source"
              label="Source"
              value={filters.source}
              options={catalog.sources}
              disabled={hostedDemo}
              onChange={(source) => setFilters((current) => ({ ...current, source }))}
            />
            <FilterSelect
              id="result-count"
              label="Results"
              value={String(topK)}
              options={RESULT_COUNTS.map(String)}
              includeAny={false}
              disabled={hostedDemo}
              onChange={(value) =>
                setTopK(Number(value) as (typeof RESULT_COUNTS)[number])
              }
            />
            <button
              className="clear-button"
              type="button"
              onClick={() => setFilters(EMPTY_FILTERS)}
              disabled={hostedDemo || (!filters.year && !filters.field && !filters.source)}
            >
              Clear
            </button>
          </div>

          {recentSearches.length > 1 ? (
            <div className="recent-searches">
              <span>Recent</span>
              <div>
                {recentSearches.slice(1, 4).map((search) => (
                  <button
                    type="button"
                    key={`${search.savedAt}-${serializeSearchParams(search)}`}
                    onClick={() => selectRecentSearch(search)}
                    title={search.query}
                  >
                    {search.query}
                  </button>
                ))}
              </div>
            </div>
          ) : null}
        </form>
      </section>

      <section className="results-section" aria-labelledby="results-title" aria-busy={loading}>
        <div className="results-header">
          <div>
            <h2 id="results-title">Results</h2>
            <p aria-live="polite">{resultSummary(response, loading, hostedDemo)}</p>
          </div>
          <div className="results-tools">
            {response && !hostedDemo ? (
              <button type="button" onClick={() => void copySearchLink()}>
                {copyLabel}
              </button>
            ) : null}
            {response ? (
              <dl className="timing">
                <Metric label="Embed" value={`${response.timing.embeddingMs.toFixed(0)} ms`} />
                <Metric label="wick" value={`${response.timing.runeMs.toFixed(2)} ms`} />
                <Metric label="Total" value={`${response.timing.totalMs.toFixed(0)} ms`} />
              </dl>
            ) : null}
          </div>
        </div>

        {hostedDemo ? (
          <div className="demo-results-note" role="status">
            <strong>Demo content only.</strong>
            <span>These are saved results from a local search, not a live Vercel query.</span>
          </div>
        ) : null}

        {activeFilters.length > 0 ? (
          <div className="active-filters">
            <strong>Applied</strong>
            <span>{activeFilters.join("  ·  ")}</span>
          </div>
        ) : null}

        {error ? (
          <div className="message error-message" role="alert">
            <strong>Search unavailable.</strong>
            <span>{error}</span>
          </div>
        ) : null}

        {!error && response?.results.length === 0 ? (
          <div className="message">
            No papers match this search. Remove a filter or use a broader description.
          </div>
        ) : null}

        <ol className={loading ? "result-list loading" : "result-list"}>
          {response?.results.map((result) => (
            <li
              key={result.id}
              style={{ "--result-delay": `${Math.min(result.rank, 8) * 40}ms` } as CSSProperties}
            >
              <span className="rank">{String(result.rank).padStart(2, "0")}</span>
              <article>
                <header className="paper-heading">
                  <div>
                    <p className="paper-meta">
                      {result.metadata.field} <span>·</span> {result.metadata.year}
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
                  <div
                    className="score"
                    aria-label={`${Math.round(result.similarity * 100)}% similar`}
                  >
                    <strong>{Math.round(result.similarity * 100)}%</strong>
                    <span className="score-track" aria-hidden="true">
                      <span
                        style={{ width: `${Math.max(0, result.similarity) * 100}%` }}
                      />
                    </span>
                    <small>similarity</small>
                  </div>
                </header>
                <details className="paper-abstract">
                  <summary>
                    <span className="abstract-open-label">Read abstract</span>
                    <span className="abstract-close-label">Hide abstract</span>
                    <span className="abstract-toggle" aria-hidden="true">
                      +
                    </span>
                  </summary>
                  <div className="abstract-body">
                    <p className="abstract">{result.metadata.abstract}</p>
                  </div>
                </details>
                <footer>
                  <span className="authors">{result.metadata.authors.join(", ")}</span>
                  <span>{result.metadata.source}</span>
                  {result.metadata.url ? (
                    <a href={result.metadata.url} target="_blank" rel="noreferrer">
                      Open paper
                    </a>
                  ) : null}
                </footer>
              </article>
            </li>
          ))}
        </ol>
      </section>

      <section className="system-section" id="system" aria-labelledby="system-title">
        <div className="section-intro">
          <h2 id="system-title">How it works</h2>
          <p>
            One embedding request. One local vector search. Metadata filters are
            applied before wick returns the nearest records.
          </p>
        </div>
        <dl className="system-grid">
          <SystemFact label="Engine" value="C++20" detail="Persistent local storage" />
          <SystemFact label="Index" value="HNSW" detail="Cosine distance" />
          <SystemFact
            label="Embedding"
            value={response ? shortModel(response.model) : "all-MiniLM-L6-v2"}
            detail={response ? `${response.dimensions} dimensions` : "384 dimensions"}
          />
          <SystemFact
            label="Corpus"
            value={catalog.records.toLocaleString()}
            detail={catalog.kind === "public" ? "public papers" : "original papers"}
          />
        </dl>
      </section>

      <section className="benchmark-section" id="benchmarks" aria-labelledby="benchmark-title">
        <div>
          <h2 id="benchmark-title">Benchmarks</h2>
          <p>
            wick records retrieval quality and system cost together, using
            repeatable local workloads.
          </p>
        </div>
        <dl>
          <div>
            <dt>Quality</dt>
            <dd>Recall@k checked against independent exact results</dd>
          </div>
          <div>
            <dt>Speed</dt>
            <dd>P50, P95, P99, QPS, and insertion throughput</dd>
          </div>
          <div>
            <dt>System</dt>
            <dd>Memory, disk use, startup time, and recovery time</dd>
          </div>
        </dl>
      </section>

      <footer className="site-footer">
        <a className="wordmark footer-wordmark" href="#">
          <span>wick</span>
        </a>
        <p>A lightweight vector database for fast similarity search.</p>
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
  includeAny = true,
  disabled = false,
  onChange,
}: {
  id: string;
  label: string;
  value: string;
  options: readonly string[];
  includeAny?: boolean;
  disabled?: boolean;
  onChange: (value: string) => void;
}) {
  return (
    <label className="filter-select" htmlFor={id}>
      <span>{label}</span>
      <select
        id={id}
        value={value}
        disabled={disabled}
        onChange={(event) => onChange(event.target.value)}
      >
        {includeAny ? <option value="">Any</option> : null}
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

function SystemFact({
  label,
  value,
  detail,
}: {
  label: string;
  value: string;
  detail: string;
}) {
  return (
    <div>
      <dt>{label}</dt>
      <dd>{value}</dd>
      <small>{detail}</small>
    </div>
  );
}

function shortModel(model: string) {
  return model.split("/").at(-1) ?? model;
}

function resultSummary(
  response: SearchResponse | null,
  loading: boolean,
  hostedDemo: boolean,
) {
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
  if (hostedDemo) {
    return `Demo only. ${response.results.length} saved ${paperLabel} from a local run`;
  }
  return `${response.results.length} ${paperLabel} for “${response.query}”`;
}
