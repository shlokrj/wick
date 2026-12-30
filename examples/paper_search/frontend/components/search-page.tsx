"use client";

import Link from "next/link";
import { useSearchParams } from "next/navigation";
import { useEffect, useState } from "react";

import { Ask } from "@/components/ask";
import { Choice } from "@/components/choice";
import { Paper } from "@/components/paper";
import { Sky } from "@/components/sky";
import { fieldName } from "@/lib/fields";
import type { SceneView } from "@/lib/scene";
import { RESULT_COUNTS } from "@/lib/search-state";
import { useSearch } from "@/lib/use-search";

const EXAMPLES = [
  "Robots that grasp new objects",
  "Why language models make things up",
  "Finding tumors with few labels",
];
const MOST = Math.max(...RESULT_COUNTS);

const HOME: SceneView = {
  shiftX: 0.42, shiftY: 0, zoom: 1.2, pitch: 0.35, split: 0, light: 1, path: 0,
};
const HOME_SMALL: SceneView = { ...HOME, shiftX: 0, shiftY: 0.5, zoom: 1.05 };
const FOUND: SceneView = { ...HOME, shiftX: 0.48, light: 0.55, path: 1 };
const FOUND_SMALL: SceneView = { ...HOME_SMALL, light: 0 };

/** The address holds the search, so links, Back and Forward all work. */
export function SearchPage() {
  const params = useSearchParams();
  const query = params.get("q")?.trim() ?? "";
  const asked = query.length >= 2;
  const address = `?${params.toString()}`;
  const [attempt, setAttempt] = useState(0);
  const [hovered, setHovered] = useState<number | null>(null);
  const { catalog, response, saved, error, loading } = useSearch(
    asked ? address : null,
    undefined,
    attempt,
  );

  useEffect(() => {
    document.title = asked ? `${query} | wick` : "wick";
  }, [asked, query]);

  function ask(next: string) {
    if (next === query) {
      setAttempt(attempt + 1);
      return;
    }
    window.history.pushState(null, "", `?${new URLSearchParams({ q: next })}`);
    window.scrollTo(0, 0);
  }

  function change(name: string, value: string) {
    const next = new URLSearchParams(params);
    if (value) {
      next.set(name, value);
    } else {
      next.delete(name);
    }
    window.history.replaceState(null, "", `?${next}`);
  }

  const filters = [
    { key: "field", label: "Field", options: catalog?.fields ?? [], name: fieldName },
    { key: "year", label: "Year", options: catalog?.years.map(String) ?? [] },
    { key: "source", label: "Source", options: catalog?.sources ?? [] },
  ].filter(({ options }) => options.length > 1);
  const count = response?.results.length ?? 0;

  return (
    <main className={asked ? "found" : "home"}>
      <Sky
        className="sky"
        view={asked ? FOUND : HOME}
        small={asked ? FOUND_SMALL : HOME_SMALL}
        response={asked ? response : null}
        hovered={hovered}
      />
      <h1 className={asked ? "unseen" : undefined}>
        <span className="line">Search by</span> <span className="line">meaning.</span>
      </h1>
      {asked ? null : <p className="lede">Find the research papers closest to your idea.</p>}
      <Ask query={query} onAsk={ask} />

      {asked ? (
        <section aria-label="Results">
          <div className="found-tools">
            <p role="status">
              {saved
                ? "Live search is off. This is a saved search."
                : error
                  ? "Search failed"
                  : response
                    ? `${count} ${count === 1 ? "paper" : "papers"} in ${response.timing.wickMs.toFixed(2)} ms`
                    : "Searching…"}
            </p>
            {saved
              ? null
              : filters.map(({ key, ...filter }) => (
                  <Choice
                    key={key}
                    {...filter}
                    value={params.get(key) ?? ""}
                    onChange={(value) => change(key, value)}
                  />
                ))}
          </div>
          <div className="found-rows" data-loading={loading || undefined} aria-busy={loading}>
            {saved ? <p className="saved-query">Results for “{response?.query}”</p> : null}
            {error ? (
              <p className="problem" role="alert">
                {error} Check that wick and the embedding service are running, then search again.
              </p>
            ) : null}
            {response && count === 0 ? (
              <p className="problem">No papers match. Clear the filters or use broader words.</p>
            ) : null}
            <ol>
              {response?.results.map((result) => (
                <Paper
                  key={result.id}
                  result={result}
                  onPoint={(on) => setHovered(on ? (result.internalId ?? null) : null)}
                />
              ))}
            </ol>
          </div>
          {response && !saved ? (
            <div className="found-more">
              {count > 0 && count < MOST && params.get("count") !== String(MOST) ? (
                <button type="button" onClick={() => change("count", String(MOST))}>
                  Show more
                </button>
              ) : null}
              <Link href={`/how${address}`}>How it found these</Link>
            </div>
          ) : null}
        </section>
      ) : (
        <ul className="examples" aria-label="Example searches">
          {EXAMPLES.map((example) => (
            <li key={example}>
              <button type="button" onClick={() => ask(example)}>{example}</button>
            </li>
          ))}
        </ul>
      )}
    </main>
  );
}
