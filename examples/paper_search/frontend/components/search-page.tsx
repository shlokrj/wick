"use client";

import { useSearchParams } from "next/navigation";
import { useEffect, useRef, useState } from "react";

import { Ask } from "@/components/ask";
import { Choice } from "@/components/choice";
import { Flow } from "@/components/flow";
import { GoLink } from "@/components/go-link";
import { Paper } from "@/components/paper";
import { fieldName } from "@/lib/fields";
import type { SceneView } from "@/lib/scene";
import { RESULT_COUNTS } from "@/lib/search-state";
import { prefersStill } from "@/lib/spring";
import { useSetStage } from "@/lib/stage";
import { useCarry, useReorder } from "@/lib/use-carry";
import { useSearch } from "@/lib/use-search";

const EXAMPLES = [
  "Robots that grasp new objects",
  "Why language models make things up",
  "Finding tumors with few labels",
];
const MOST = Math.max(...RESULT_COUNTS);

const HOME: SceneView = {
  shiftX: 0.42, shiftY: 0, zoom: 1.2, pitch: 0.35, split: 0, light: 1, path: 0, anchor: 0,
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

  useSetStage(
    asked ? FOUND : HOME,
    asked ? FOUND_SMALL : HOME_SMALL,
    asked ? response : null,
    asked ? hovered : null,
  );
  const main = useRef<HTMLElement>(null);
  const list = useRef<HTMLOListElement>(null);
  useCarry(main, asked);
  const turns = useReorder(list, response?.results.map(({ id }) => id) ?? []);

  useEffect(() => {
    document.title = asked ? `${query} | wick` : "wick";
  }, [asked, query]);

  function ask(next: string) {
    if (next === query) {
      setAttempt(attempt + 1);
      return;
    }
    window.history.pushState(null, "", `?${new URLSearchParams({ q: next })}`);
    window.scrollTo({ top: 0, behavior: prefersStill() ? "auto" : "smooth" });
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
    <main ref={main} className={asked ? "found" : "home"}>
      {asked ? <h1 className="unseen">Results for {query}</h1> : null}
      <div className="passing" data-away={asked || undefined} inert={asked}>
        <h1>
          <span className="line">Search by</span> <span className="line">meaning.</span>
        </h1>
        <p className="lede">Find the research papers closest to your idea.</p>
      </div>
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
            <div className="rows">
              <Flow watch={response} />
              <ol ref={list}>
                {response?.results.map((result) => (
                  <Paper
                    key={result.id}
                    result={result}
                    turn={turns.get(result.id) ?? 0}
                    onPoint={(on) => setHovered(on ? (result.internalId ?? null) : null)}
                  />
                ))}
              </ol>
            </div>
          </div>
          {response && !saved ? (
            <div className="found-more">
              {count > 0 && count < MOST && params.get("count") !== String(MOST) ? (
                <button type="button" onClick={() => change("count", String(MOST))}>
                  Show more
                </button>
              ) : null}
              <GoLink href={`/how${address}`}>How it found these</GoLink>
            </div>
          ) : null}
        </section>
      ) : null}
      <div className="examples passing" data-away={asked || undefined} inert={asked}>
        <Flow />
        <ul aria-label="Example searches">
          {EXAMPLES.map((example) => (
            <li key={example}>
              <button type="button" data-flow onClick={() => ask(example)}>{example}</button>
            </li>
          ))}
        </ul>
      </div>
    </main>
  );
}
