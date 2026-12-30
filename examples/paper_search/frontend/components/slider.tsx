"use client";

import { useRef } from "react";

import { Glass } from "./glass";
import { useGlide } from "./use-glide";

type SliderProps = {
  label: string;
  /** What the current value means, shown beside the label and read aloud. */
  valueText: string;
  value: number;
  max: number;
  onChange: (value: number) => void;
  ends?: [string, string];
};

/** A native range input under a glass thumb, so keys and screen readers work. */
export function Slider({
  label,
  valueText,
  value,
  max,
  onChange,
  ends,
}: SliderProps) {
  const body = useRef<HTMLSpanElement>(null);
  useGlide(body, value / max, 700, 42);
  return (
    <label className="slider">
      <span className="slider-head">
        <span>{label}</span>
        <output>{valueText}</output>
      </span>
      <span ref={body} className="slider-body">
        <input
          type="range"
          min={0}
          max={max}
          step={1}
          value={value}
          aria-label={label}
          aria-valuetext={valueText}
          onChange={(event) => onChange(Number(event.target.value))}
        />
        <span className="slider-track" aria-hidden="true">
          <span className="slider-fill" />
        </span>
        <span className="slider-thumb" aria-hidden="true">
          <Glass radius={17} bezel={13} bend={30} blur={1.5} fringe={false} />
        </span>
      </span>
      {ends ? (
        <span className="slider-ends" aria-hidden="true">
          <span>{ends[0]}</span>
          <span>{ends[1]}</span>
        </span>
      ) : null}
    </label>
  );
}
