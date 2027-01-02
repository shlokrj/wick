"use client";

import { useSearchParams } from "next/navigation";
import { useRef, useState } from "react";

import { Count } from "@/components/count";
import { Slider } from "@/components/slider";
import type { SceneView } from "@/lib/scene";
import { DEPTH, DEPTHS } from "@/lib/search";
import { useSetStage } from "@/lib/stage";
import { useSearch } from "@/lib/use-search";

const STEPS = [
  "Start at the top, where a few papers make for long jumps.",
  "Move to the closest paper, then drop down a layer.",
  "At the bottom, check only the papers nearby.",
];
const STACK: SceneView = {
  shiftX: -0.08, shiftY: 0, zoom: 1, pitch: 0.45, split: 1, light: 1, path: 1, anchor: 1,
};
const STACK_SMALL: SceneView = { ...STACK, shiftX: -0.16, zoom: 0.95 };

export function HowPage() {
  const params = useSearchParams();
  const [step, setStep] = useState(DEPTHS.indexOf(DEPTH.initial));
  const [depth, setDepth] = useState<number>(DEPTH.initial);
  const wait = useRef(0);
  const { demo, records, response, error, loading } = useSearch(`?${params.toString()}`, depth);
  useSetStage(STACK, STACK_SMALL, response);
  const filtered = response !== null && Object.keys(response.filters).length > 0;
  const compared = response?.trace?.compared;

  /** Search a moment after the slider stops, not at every step. */
  function move(next: number) {
    setStep(next);
    window.clearTimeout(wait.current);
    wait.current = window.setTimeout(() => setDepth(DEPTHS[next]), 70);
  }

  return (
    <main className="how">
      <div className="how-words">
        <h1>
          <span className="line"><Count value={records} /> papers.</span>{" "}
          <span className="line">
            {compared === undefined ? "A few" : <Count value={compared} />} checked.
          </span>
        </h1>
        <ol className="steps">
          {STEPS.map((words) => (
            <li key={words}>{words}</li>
          ))}
        </ol>
        {response ? (
          <>
            {filtered ? (
              <p>This search has a filter, so wick keeps looking wider until enough papers match.</p>
            ) : (
              <Slider
                label="Search depth"
                valueText={String(DEPTHS[step])}
                value={step}
                max={DEPTHS.length - 1}
                ends={["Faster", "More thorough"]}
                onChange={move}
              />
            )}
            <p className="how-query">
              {demo ? "A recorded search" : "The search"} for “{response.query}”. It took{" "}
              {response.timing.wickMs.toFixed(2)} ms.
            </p>
          </>
        ) : loading ? null : (
          <p className="how-query">{error || "The demo has no search like that."}</p>
        )}
      </div>
      <div className="stack" data-stage aria-hidden="true" />
    </main>
  );
}
