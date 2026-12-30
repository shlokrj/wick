"use client";

import { useCallback, useEffect, useRef, useState } from "react";

import { Ask } from "@/components/ask";
import { Choice } from "@/components/choice";
import { CopyButton } from "@/components/copy-button";
import { Dither } from "@/components/dither";
import { Glass } from "@/components/glass";
import { Paper } from "@/components/paper";
import { Slider } from "@/components/slider";
import { ThemeSwitch, useTheme } from "@/components/theme-switch";
import { UseIt } from "@/components/use-it";
import { DEFAULT_CATALOG, type CorpusCatalog } from "@/lib/catalog";
import { fieldName } from "@/lib/fields";
import {
  HOSTED_DEMO_CATALOG,
  HOSTED_DEMO_RESPONSE,
  type SearchResponse,
} from "@/lib/hosted-demo";
import { parsePaperMap, type PaperMap } from "@/lib/paper-map";
import { PaperScene, type SceneView } from "@/lib/scene";
import { DEPTH } from "@/lib/search";
import { buildPath } from "@/lib/search-path";
import {
  addRecentSearch,
  parseRecentSearches,
  parseSearchParams,
  RECENT_SEARCHES_KEY,
  RESULT_COUNTS,
  serializeSearchParams,
  type RecentSearch,
  type SearchPageState,
} from "@/lib/search-state";

const EXAMPLES = [
  "Robots that grasp new objects",
  "Why language models make things up",
  "Finding tumors with few labels",
];
const STEPS = [
  {
    title: "Start sparse",
    text: "The top layers hold a handful of papers, so the first jumps are long.",
    until: 1 / 3,
  },
  {
    title: "Drop closer",
    text: "Each layer moves to the nearest neighbor, then drops to the one below.",
    until: 5 / 6,
  },
  {
    title: "Look around",
    text: "The last layer holds every paper. wick only checks the ones nearby.",
    until: 1.1,
  },
];
const SECTIONS = [
  { id: "results", name: "Results" },
  { id: "layers", name: "How it searches" },
  { id: "use", name: "Use it" },
];
const COUNTS = [...RESULT_COUNTS].sort((left, right) => left - right);
const DEPTH_STEPS = 60;
const TITLE = "wick";
const EMPTY = { year: "", field: "", source: "" };
const HERO: SceneView = {
  shiftX: 0.42, shiftY: 0, zoom: 1.2, pitch: 0.35, split: 0, light: 1, path: 0,
};
const HERO_SMALL: SceneView = { ...HERO, shiftX: 0, shiftY: 0.5, zoom: 1.05 };

type Search = SearchPageState & { depth: number };

export default function Home() {
  const theme = useTheme();
  const [text, setText] = useState("");
  const [foundText, setFoundText] = useState("");
  const [search, setSearch] = useState<Search>({
    query: DEFAULT_CATALOG.defaultQuery,
    filters: EMPTY,
    topK: RESULT_COUNTS[0],
    depth: DEPTH.initial,
  });
  const [catalog, setCatalog] = useState<CorpusCatalog>(HOSTED_DEMO_CATALOG);
  const [response, setResponse] = useState<SearchResponse | null>(null);
  const [recent, setRecent] = useState<RecentSearch[]>([]);
  const [saved, setSaved] = useState(false);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState("");
  const [map, setMap] = useState<PaperMap | null>(null);

  const canvas = useRef<HTMLCanvasElement>(null);
  const scene = useRef<PaperScene | null>(null);
  const layerTags = useRef<HTMLDivElement>(null);
  const [step, setStep] = useState(0);
  const [section, setSection] = useState("");

  const heroInput = useRef<HTMLInputElement>(null);
  const resultsInput = useRef<HTMLInputElement>(null);
  const results = useRef<HTMLElement>(null);
  const layers = useRef<HTMLElement>(null);
  const finish = useRef<HTMLElement>(null);
  const turn = useRef(0);
  const wait = useRef(0);
  const address = useRef("");

  const run = useCallback(async (next: Search, history: "push" | "replace" | "none" = "replace") => {
    const mine = ++turn.current;
    setLoading(true);
    setError("");
    try {
      const { year, field, source } = next.filters;
      const reply = await fetch("/api/search", {
        method: "POST",
        headers: { "content-type": "application/json" },
        body: JSON.stringify({
          query: next.query,
          topK: next.topK,
          depth: next.depth,
          filters: {
            ...(year ? { year: Number(year) } : {}),
            ...(field ? { field } : {}),
            ...(source ? { source } : {}),
          },
        }),
      });
      const body = (await reply.json()) as SearchResponse | { error: string };
      if (mine !== turn.current) {
        return;
      }
      if (!reply.ok || "error" in body) {
        throw new Error("error" in body ? body.error : "The search did not finish.");
      }
      setResponse(body);
      setSaved(false);
      if (history !== "none") {
        const link = serializeSearchParams(next);
        if (history === "push" && link !== window.location.search) {
          window.history.pushState(null, "", link);
        } else {
          window.history.replaceState(null, "", link);
        }
        setRecent((current) => {
          const list = addRecentSearch(current, {
            query: next.query,
            filters: next.filters,
            topK: next.topK,
          });
          try {
            window.localStorage.setItem(RECENT_SEARCHES_KEY, JSON.stringify(list));
          } catch {
            // Recent searches are a convenience. Searching works without them.
          }
          return list;
        });
      }
      address.current = window.location.search;
      const asked = new URLSearchParams(window.location.search).has("q");
      document.title = asked ? `${next.query} | wick` : TITLE;
    } catch (reason) {
      if (mine === turn.current) {
        setError(reason instanceof Error ? reason.message : "The search did not finish.");
      }
    } finally {
      if (mine === turn.current) {
        setLoading(false);
      }
    }
  }, []);

  // Load the map and the first search.
  useEffect(() => {
    let live = true;
    async function start() {
      const [active, papers] = await Promise.all([loadCatalog(), loadMap()]);
      if (!live) {
        return;
      }
      if (papers && papers.count === (active ?? HOSTED_DEMO_CATALOG).records) {
        setMap(papers);
      }
      if (!active) {
        setSaved(true);
        setResponse(HOSTED_DEMO_RESPONSE);
        setFoundText(HOSTED_DEMO_RESPONSE.query);
        return;
      }
      setCatalog(active);
      const asked = new URLSearchParams(window.location.search).has("q");
      const first = {
        ...parseSearchParams(window.location.search, active),
        depth: DEPTH.initial as number,
      };
      setSearch(first);
      setText(asked ? first.query : "");
      setFoundText(first.query);
      try {
        setRecent(parseRecentSearches(window.localStorage.getItem(RECENT_SEARCHES_KEY), active));
      } catch {
        // Storage may be blocked.
      }
      await run(first, asked ? "replace" : "none");
    }
    void start();
    return () => {
      live = false;
    };
  }, [run]);

  // Draw the papers, and move the camera with the scroll.
  useEffect(() => {
    if (!map || !canvas.current) {
      return;
    }
    const still = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
    let drawing: PaperScene;
    try {
      drawing = new PaperScene(canvas.current, map, still, (current) => {
        const small = window.innerWidth < 900;
        const height = window.innerHeight;
        const top = (element: HTMLElement | null) =>
          element ? element.getBoundingClientRect().top : Infinity;
        const base = small ? HERO_SMALL : HERO;

        const toResults = ramp(1 - top(results.current) / height, 0.1, 0.9);
        const inside = layers.current
          ? -top(layers.current) / Math.max(layers.current.offsetHeight - height, 1)
          : 0;
        const toLayers = ramp(1 - top(layers.current) / height, 0.35, 1);
        const toEnd = ramp(1 - top(finish.current) / height, 0, 0.7);
        const split = toLayers * (1 - toEnd);

        current.aim({
          shiftX: small ? toLayers * -0.2 : base.shiftX + toResults * 0.06 - toLayers * 0.12,
          shiftY: small ? base.shiftY * (1 - toLayers) + toLayers * 0.08 : 0,
          zoom: base.zoom - toLayers * (small ? 0.1 : 0.28),
          pitch: 0.35 + toLayers * 0.1,
          split,
          light: (1 - toResults * (small ? 0.75 : 0.45) + toLayers * (small ? 0.6 : 0.3)) * (1 - toEnd * 0.85),
          path: Math.max(small ? 0 : toResults, toLayers) * (1 - toEnd),
        });
        const { index, reveal } = revealAt((inside - 0.02) / 0.94);
        current.setScrub(toLayers > 0.5 ? reveal : null);
        setStep(index);
        const here = [finish, layers, results].find(({ current: part }) => top(part) < height / 2);
        setSection(here?.current?.id ?? "");

        const tags = layerTags.current;
        if (tags) {
          tags.style.opacity = String(ramp(current.split, 0.7, 1));
          for (const tag of tags.children) {
            const label = tag as HTMLElement;
            const y = current.layerTop(Number(label.dataset.layer));
            label.style.transform = `translateY(${y}px)`;
          }
        }
      });
    } catch {
      return; // Without WebGL the page still searches.
    }
    scene.current = drawing;
    return () => {
      drawing.destroy();
      scene.current = null;
    };
  }, [map]);

  useEffect(() => {
    scene.current?.setDark(theme === "dark");
  }, [theme, map]);

  useEffect(() => {
    const found = response?.results.flatMap(({ internalId }) => internalId ?? []) ?? [];
    scene.current?.setPath(buildPath(response?.trace?.steps ?? [], found), found);
  }, [response, map]);

  // Back and Forward step through past searches.
  useEffect(() => {
    function restore() {
      // Links to a section also land here, with the same search.
      if (saved || window.location.search === address.current) {
        return;
      }
      const asked = new URLSearchParams(window.location.search).has("q");
      const past = parseSearchParams(window.location.search, catalog);
      setText(asked ? past.query : "");
      setFoundText(past.query);
      const next = { ...search, ...past };
      setSearch(next);
      void run(next, "none");
    }
    window.addEventListener("popstate", restore);
    return () => window.removeEventListener("popstate", restore);
  }, [catalog, run, saved, search]);

  useEffect(() => {
    function focusSearch(event: KeyboardEvent) {
      const typing = event.target instanceof HTMLElement && event.target.matches("input, select");
      if (event.key === "/" && !typing && !event.metaKey && !event.ctrlKey) {
        event.preventDefault();
        const past = (results.current?.getBoundingClientRect().top ?? Infinity) < window.innerHeight / 2;
        const box = past ? resultsInput.current : heroInput.current;
        box?.focus();
        box?.select();
      }
    }
    window.addEventListener("keydown", focusSearch);
    return () => window.removeEventListener("keydown", focusSearch);
  }, []);

  /** Sliders search as they move, a moment after the last change. */
  function adjust(change: Partial<Search>) {
    const next = { ...search, ...change };
    setSearch(next);
    window.clearTimeout(wait.current);
    wait.current = window.setTimeout(() => void run(next), 70);
  }

  function ask(change: Partial<Search> & { query: string }) {
    const query = change.query.trim();
    if (query.length < 2) {
      return;
    }
    const next = { ...search, ...change, query };
    window.clearTimeout(wait.current);
    setSearch(next);
    setText(query);
    setFoundText(query);
    void run(next, "push");
    // Move on to the results, which also closes a phone's keyboard.
    results.current?.focus({ preventScroll: true });
    const still = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
    results.current?.scrollIntoView({ behavior: still ? "auto" : "smooth" });
  }

  const compared = response?.trace?.compared;
  const layerSizes = map?.layerSizes ?? [];
  const suggestions = [
    ...recent.map((item) => ({ ...item, key: serializeSearchParams(item) })),
    ...EXAMPLES.map((query) => ({ query, key: query })),
  ]
    .filter((item, index, all) => all.findIndex(({ query }) => query === item.query) === index)
    .slice(0, 3);

  return (
    <>
      <a className="skip" href="#results">Skip to results</a>
      <canvas ref={canvas} className="sky" aria-hidden="true" />
      <div ref={layerTags} className="layer-tags" aria-hidden="true">
        {layerSizes.map((size, layer) => (
          <span key={layer} data-layer={layer}>
            {size.toLocaleString("en-US")} {size === 1 ? "paper" : "papers"}
          </span>
        ))}
      </div>

      <header className="bar">
        <Glass className="bar-glass" radius={28} bezel={16} bend={40} blur={9}>
          <a className="name" href="#top" translate="no">wick</a>
          <nav aria-label="Main">
            {SECTIONS.map(({ id, name }) => (
              <a key={id} href={`#${id}`} aria-current={section === id ? "location" : undefined}>
                {name}
              </a>
            ))}
          </nav>
          <ThemeSwitch />
        </Glass>
      </header>

      <main id="top">
        <section className="hero" aria-labelledby="title">
          <Dither as="h1" id="title">
            <span className="line">Search by</span> <span className="line">meaning.</span>
          </Dither>
          <p className="lede">
            <span className="line">Every point is a research paper.</span>{" "}
            <span className="line">wick finds the ones closest to your idea.</span>
          </p>
          <Ask ref={heroInput} value={text} onChange={setText} onAsk={() => ask({ query: text })} />
          <div className="shortcuts">
            <span id="try">Try</span>
            <ul aria-labelledby="try">
              {suggestions.map(({ key, ...item }) => (
                <li key={key}>
                  <button type="button" onClick={() => ask(item)}>{item.query}</button>
                </li>
              ))}
            </ul>
          </div>
        </section>

        <section
          className="found"
          id="results"
          ref={results}
          tabIndex={-1}
          aria-labelledby="found-title"
        >
          <div className="found-list">
            <Dither id="found-title">Closest papers</Dither>
            <Ask
              ref={resultsInput}
              value={foundText}
              onChange={setFoundText}
              onAsk={() => ask({ query: foundText })}
            />
            <div className="found-tools">
              <p role="status">
                {saved
                  ? "A saved search. Live search is not running."
                  : response
                    ? `${response.results.length} of ${catalog.records.toLocaleString("en-US")} papers`
                    : "Searching…"}
              </p>
              {response && !saved ? (
                <CopyButton label="Copy link" text={() => window.location.href} />
              ) : null}
            </div>
            <div className="found-rows" data-loading={loading || undefined} aria-busy={loading}>
              {error ? (
                <p className="problem" role="alert">
                  {error} Check that wick and the embedding service are running, then search again.
                </p>
              ) : null}
              {response?.results.length === 0 ? (
                <p className="problem">No papers match. Set Field to Any, or use broader words.</p>
              ) : null}
              <ol>
                {response?.results.map((result) => (
                  <Paper
                    key={result.id}
                    result={result}
                    onPoint={(on) =>
                      scene.current?.setHover(on ? (result.internalId ?? null) : null)
                    }
                  />
                ))}
              </ol>
            </div>
          </div>

          <aside className="tune" aria-label="Search settings">
            <Glass className="tune-glass" radius={32} bezel={26} bend={70} blur={5}>
              <dl>
                <div>
                  <dt>Search time</dt>
                  <dd>
                    {response ? showTime(response.timing.wickMs) : "0.00"}
                    <small>ms</small>
                  </dd>
                </div>
                <div>
                  <dt>Comparisons</dt>
                  <dd>{compared === undefined ? "n/a" : compared.toLocaleString("en-US")}</dd>
                </div>
              </dl>
              <Slider
                label="Depth"
                valueText={String(search.depth)}
                value={depthToStep(search.depth)}
                max={DEPTH_STEPS}
                ends={["Faster", "More thorough"]}
                disabled={saved}
                onChange={(value) => adjust({ depth: stepToDepth(value) })}
              />
              <Slider
                label="Results"
                valueText={String(search.topK)}
                value={Math.max(0, COUNTS.findIndex((count) => count === search.topK))}
                max={COUNTS.length - 1}
                ends={[String(COUNTS[0]), String(COUNTS[COUNTS.length - 1])]}
                disabled={saved}
                onChange={(index) => adjust({ topK: COUNTS[index] })}
              />
              <Choice
                label="Field"
                value={search.filters.field}
                options={catalog.fields}
                name={fieldName}
                disabled={saved}
                onChange={(field) => adjust({ filters: { ...search.filters, field } })}
              />
              {catalog.years.length > 1 ? (
                <Choice
                  label="Year"
                  value={search.filters.year}
                  options={catalog.years.map(String)}
                  disabled={saved}
                  onChange={(year) => adjust({ filters: { ...search.filters, year } })}
                />
              ) : null}
              {catalog.sources.length > 1 ? (
                <Choice
                  label="Source"
                  value={search.filters.source}
                  options={catalog.sources}
                  disabled={saved}
                  onChange={(source) => adjust({ filters: { ...search.filters, source } })}
                />
              ) : null}
            </Glass>
          </aside>
        </section>

        <section className="layers" id="layers" ref={layers} aria-labelledby="layers-title">
          <div className="layers-stage">
            <Dither id="layers-title">
              <span className="line">{catalog.records.toLocaleString("en-US")} papers.</span>{" "}
              <span className="line">
                {compared ? compared.toLocaleString("en-US") : "A few hundred"} comparisons.
              </span>
            </Dither>
            <ol className="steps">
              {STEPS.map(({ title, text: words }, index) => (
                <li key={title} aria-current={step === index ? "step" : undefined}>
                  <h3>{title}</h3>
                  <p>{words}</p>
                </li>
              ))}
            </ol>
          </div>
        </section>

        <section className="finish" id="use" ref={finish} aria-labelledby="use-title">
          <Dither id="use-title" className="statement" scrub>
            A vector database written from scratch in C++. Its index, storage and crash recovery are all its own.
          </Dither>
          <UseIt query={response?.query ?? search.query} topK={search.topK} depth={search.depth} />
        </section>
      </main>

      <footer>
        <a className="name" href="#top" translate="no">wick</a>
        <nav aria-label="Footer">
          {SECTIONS.map(({ id, name }) => (
            <a key={id} href={`#${id}`}>{name}</a>
          ))}
        </nav>
        <p>
          Papers from <a href="https://arxiv.org/">arXiv</a>. Made by{" "}
          <a href="https://shlok.fyi/">shlok.fyi</a>
        </p>
      </footer>
    </>
  );
}

/** Keeps the readout to four characters, so it never pushes its neighbor. */
function showTime(ms: number) {
  return ms.toFixed(ms < 10 ? 2 : ms < 100 ? 1 : 0);
}

/** Gives each step an even share of the scroll, whatever share of layers it covers. */
function revealAt(progress: number) {
  const at = Math.min(Math.max(progress, 0), 1) * STEPS.length;
  const index = Math.min(Math.floor(at), STEPS.length - 1);
  const from = index === 0 ? 0 : STEPS[index - 1].until;
  return { index, reveal: from + (STEPS[index].until - from) * (at - index) };
}

function ramp(value: number, from: number, to: number) {
  const t = Math.min(Math.max((value - from) / (to - from), 0), 1);
  return t * t * (3 - 2 * t);
}

function stepToDepth(step: number) {
  return Math.round(DEPTH.min * (DEPTH.max / DEPTH.min) ** (step / DEPTH_STEPS));
}

function depthToStep(depth: number) {
  return Math.round((Math.log(depth / DEPTH.min) / Math.log(DEPTH.max / DEPTH.min)) * DEPTH_STEPS);
}

async function loadCatalog(): Promise<CorpusCatalog | null> {
  try {
    const reply = await fetch("/api/status", { cache: "no-store" });
    const body = (await reply.json()) as { ready: boolean; catalog: CorpusCatalog };
    return reply.ok && body.ready ? body.catalog : null;
  } catch {
    return null;
  }
}

async function loadMap(): Promise<PaperMap | null> {
  try {
    const [rows, fields] = await Promise.all([fetch("/papers.map"), fetch("/papers.json")]);
    return rows.ok && fields.ok
      ? parsePaperMap(await rows.arrayBuffer(), (await fields.json()) as string[])
      : null;
  } catch {
    return null;
  }
}
