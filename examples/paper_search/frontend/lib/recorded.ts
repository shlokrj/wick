import index from "./recorded.json";
import type { SearchTrace } from "./search-path";
import type { SearchResponse } from "./types";

/** Real searches saved by `scripts/record-demo.mjs`, for when no engine is running. */
export const RECORDED = index;

const USUAL_DEPTH = 64;
const SMALL_WORDS = new Set(["a", "an", "and", "for", "from", "in", "of", "on", "that", "the", "to", "with"]);

type Depths = Record<string, { found: number[]; wickMs: number; trace: SearchTrace | null }>;

/** The recorded questions that share the most words with what was typed. */
export function suggest(text: string, limit = 6): string[] {
  const typed = words(text);
  if (typed.length === 0) {
    return RECORDED.questions.slice(0, limit);
  }
  return RECORDED.questions
    .map((question) => {
      const own = words(question);
      const hits = typed.filter((word) => own.some((other) => other.startsWith(word) || stem(other) === stem(word)));
      return { question, hits: hits.length };
    })
    .filter(({ hits }) => hits > 0)
    .sort((left, right) => right.hits - left.hits)
    .slice(0, limit)
    .map(({ question }) => question);
}

/** Null when nobody recorded this question. */
export async function loadRecorded(
  query: string,
  depth: number,
  signal: AbortSignal,
): Promise<SearchResponse | null> {
  const at = RECORDED.questions.findIndex((question) => question.toLowerCase() === query.toLowerCase());
  if (at < 0) {
    return null;
  }
  const usual = await load<SearchResponse>(`/demo/${at}.json`, signal);
  if (depth === USUAL_DEPTH) {
    return usual;
  }
  const other = (await load<Depths>(`/demo/${at}.depths.json`, signal))[depth];
  return other
    ? { ...usual, found: other.found, trace: other.trace, timing: { ...usual.timing, wickMs: other.wickMs } }
    : usual;
}

async function load<T>(path: string, signal: AbortSignal): Promise<T> {
  const reply = await fetch(path, { signal });
  if (!reply.ok) {
    throw new Error("The recorded search did not load.");
  }
  return (await reply.json()) as T;
}

function words(text: string): string[] {
  const all = text.toLowerCase().match(/[a-z0-9]+/g) ?? [];
  const useful = all.filter((word) => !SMALL_WORDS.has(word));
  return useful.length > 0 ? useful : all.slice(-1);
}

/** Close enough to match "robot" with "robots" and "predicting" with "predict". */
function stem(word: string): string {
  return word.length > 4 ? word.replace(/(ing|ions?|ed|es|s)$/, "") : word;
}
