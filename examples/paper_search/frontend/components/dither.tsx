"use client";

import { useEffect, useRef, type ReactNode } from "react";

import { DitherLight } from "@/lib/dither-light";

import { useTheme } from "./theme-switch";

type DitherProps = {
  as?: "h1" | "h2";
  id?: string;
  className?: string;
  /** Assemble with the scroll instead of once on arrival. */
  scrub?: boolean;
  children: ReactNode;
};

/** A heading that assembles from points, then sits in moving, dithered light. */
export function Dither({
  as: Tag = "h2",
  id,
  className = "",
  scrub = false,
  children,
}: DitherProps) {
  const text = useRef<HTMLSpanElement>(null);
  const canvas = useRef<HTMLCanvasElement>(null);
  const light = useRef<DitherLight | null>(null);
  const dark = useTheme() === "dark";

  useEffect(() => {
    if (!text.current || !canvas.current) {
      return;
    }
    const words = text.current;
    const still = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
    try {
      light.current = new DitherLight(canvas.current, words, still, scrub);
    } catch {
      words.dataset.solid = ""; // Without WebGL the heading is plain text.
    }
    return () => {
      light.current?.destroy();
      light.current = null;
    };
  }, [scrub]);

  useEffect(() => {
    light.current?.setDark(dark);
  }, [dark]);

  // The words can change, such as the number of comparisons.
  useEffect(() => {
    light.current?.setText(text.current?.textContent ?? "");
  });

  return (
    <Tag id={id} className={`dither ${className}`}>
      <canvas ref={canvas} aria-hidden="true" />
      <span ref={text}>{children}</span>
    </Tag>
  );
}
