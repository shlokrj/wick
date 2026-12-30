"use client";

import { useSearchParams } from "next/navigation";
import { useRef, useState } from "react";

import { Count } from "@/components/count";
import { Slider } from "@/components/slider";
import type { SceneView } from "@/lib/scene";
import { DEPTH } from "@/lib/search";
import { useSetStage } from "@/lib/stage";
import { useSearch } from "@/lib/use-search";

const STEPS = [
  "Start at the top, where a few papers make for long jumps.",
  "Move to the closest paper, then drop down a layer.",
  "At the bottom, check only the papers nearby.",
];
const DEPTH_STEPS = 60;
const STACK: SceneView = {
  shiftX: -0.08, shiftY: 0, zoom: 1, pitch: 0.45, split: 1, light: 1, path: 1, anchor: 1,
};
const STACK_SMALL: SceneView = { ...STACK, shiftX: -0.16, zoom: 0.95 };

export function HowPage() {
  const params = useSearchParams();
  const [step, setStep] = useState(depthToStep(DEPTH.initial));
  const [depth, setDepth] = useState<number>(DEPTH.initial);
  const wait = useRef(0);
  const { catalog, response, saved, error } = useSearch(`?${params.toString()}`, depth);
  const live = response && !saved ? response : null;
  useSetStage(STACK, STACK_SMALL, live);
  const filtered = live !== null && Object.keys(live.filters).length > 0;
  const compared = live?.trace?.compared;

  /** Search a moment after the slider stops, not at every step. */
  function move(next: number) {
    setStep(next);
    window.clearTimeout(wait.current);
    wait.current = window.setTimeout(() => setDepth(stepToDepth(next)), 70);
  }

  return (
    <main className="how">
      <div className="how-words">
        <h1>
          <span className="line"><Count value={catalog?.records ?? 100_000} /> papers.</span>{" "}
          <span className="line">
            {compared === undefined ? "A few" : <Count value={compared} />} checked.
          </span>
        </h1>
        <ol className="steps">
          {STEPS.map((words) => (
            <li key={words}>{words}</li>
          ))}
        </ol>
        {live ? (
          <>
            {filtered ? (
              <p>This search has a filter, so wick keeps looking wider until enough papers match.</p>
            ) : (
              <Slider
                label="Search depth"
                valueText={String(stepToDepth(step))}
                value={step}
                max={DEPTH_STEPS}
                ends={["Faster", "More thorough"]}
                onChange={move}
              />
            )}
            <p className="how-query">
              Showing the search for “{live.query}”. It took {live.timing.wickMs.toFixed(2)} ms.
            </p>
          </>
        ) : saved || error ? (
          <p className="how-query">Start wick to see the path of a real search.</p>
        ) : null}
      </div>
      <div className="stack" data-stage aria-hidden="true" />
    </main>
  );
}

function stepToDepth(step: number) {
  return Math.round(DEPTH.min * (DEPTH.max / DEPTH.min) ** (step / DEPTH_STEPS));
}

function depthToStep(depth: number) {
  return Math.round((Math.log(depth / DEPTH.min) / Math.log(DEPTH.max / DEPTH.min)) * DEPTH_STEPS);
}
