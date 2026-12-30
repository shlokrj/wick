"use client";

import { useEffect, useRef, type RefObject } from "react";

import { createLoop, prefersStill, Spring } from "@/lib/spring";

/** Springs `--at` toward a value from 0 to 1. `--stretch` follows its speed. */
export function useGlide(
  ref: RefObject<HTMLElement | null>,
  target: number,
  stiffness = 420,
  damping = 30,
) {
  const move = useRef<(target: number) => void>(() => {});

  useEffect(() => {
    const element = ref.current;
    if (!element) {
      return;
    }
    const still = prefersStill();
    let spring: Spring | null = null;
    function write(value: number, speed: number) {
      element!.style.setProperty("--at", value.toFixed(4));
      element!.style.setProperty("--stretch", Math.min(Math.abs(speed) * 0.05, 0.32).toFixed(3));
    }
    const loop = createLoop((seconds) => {
      const moving = spring!.step(seconds, 0.0005);
      write(spring!.value, spring!.velocity);
      return moving;
    });
    move.current = (next) => {
      if (!spring || still) {
        spring = new Spring(next, stiffness, damping);
        write(next, 0);
        return;
      }
      spring.target = next;
      loop.wake();
    };
    return () => loop.stop();
  }, [ref, stiffness, damping]);

  useEffect(() => move.current(target), [target]);
}
