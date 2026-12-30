"use client";

import { useEffect, useRef } from "react";

import { createLoop, prefersStill, Spring } from "@/lib/spring";

/**
 * A droplet that flows between the `data-flow` items beside it. Its front edge
 * is quicker than its back, so it stretches on the way and settles on arrival.
 * With nothing under the pointer it rests on the current item, or fades.
 */
export function Flow({ watch, liquid = false }: { watch?: unknown; liquid?: boolean }) {
  const drop = useRef<HTMLSpanElement>(null);
  const sync = useRef(() => {});

  useEffect(() => {
    const element = drop.current;
    const parent = element?.parentElement;
    if (!element || !parent) {
      return;
    }
    const still = prefersStill();
    // left, right, top, bottom
    const edges = [0, 1, 2, 3].map(() => new Spring(0, 520, 38));
    let item: HTMLElement | null = null;
    let shown = false;

    function draw() {
      const [left, right, top, bottom] = edges.map(({ value }) => value);
      element!.style.width = `${Math.max(right - left, 0)}px`;
      element!.style.height = `${Math.max(bottom - top, 0)}px`;
      element!.style.transform = `translate(${left}px, ${top}px)`;
    }

    function measure() {
      if (!item?.isConnected) {
        return;
      }
      const box = item.getBoundingClientRect();
      const from = parent!.getBoundingClientRect();
      [box.left - from.left, box.right - from.left, box.top - from.top, box.bottom - from.top]
        .forEach((value, index) => (edges[index].target = value));
    }

    const loop = createLoop((seconds) => {
      measure();
      const moving = edges.map((edge) => edge.step(seconds, 0.05));
      draw();
      return moving.some(Boolean);
    });

    function go(next: HTMLElement | null) {
      if (next && !next.isConnected) {
        next = null;
      }
      item = next;
      element!.dataset.on = next ? "true" : "false";
      if (next) {
        measure();
        if (!shown || still) {
          edges.forEach((edge) => edge.jump(edge.target));
          draw();
        } else {
          // The edges in front of the movement pull; the ones behind follow.
          const ahead = [
            edges[0].target < edges[0].value,
            edges[1].target > edges[1].value,
            edges[2].target < edges[2].value,
            edges[3].target > edges[3].value,
          ];
          edges.forEach((edge, index) => {
            const { value, velocity, target } = edge;
            edges[index] = ahead[index] ? new Spring(value, 760, 46) : new Spring(value, 300, 30);
            edges[index].velocity = velocity;
            edges[index].target = target;
          });
          loop.wake();
        }
      }
      shown = next !== null;
    }

    const resting = () => parent.querySelector<HTMLElement>("[data-flow][aria-current]");
    const find = (target: EventTarget | null) =>
      target instanceof Element ? target.closest<HTMLElement>("[data-flow]") : null;
    const over = (event: PointerEvent) => {
      const next = find(event.target);
      if (event.pointerType !== "touch" && next && next !== item) {
        go(next);
      }
    };
    const leave = () => go(resting());
    const focus = (event: FocusEvent) => {
      if (event.target instanceof Element && event.target.matches(":focus-visible")) {
        go(find(event.target) ?? resting());
      }
    };
    const resize = new ResizeObserver(() => item && loop.wake());

    sync.current = () => go(resting());
    go(resting());
    resize.observe(parent);
    parent.addEventListener("pointerover", over);
    parent.addEventListener("pointerleave", leave);
    parent.addEventListener("focusin", focus);
    parent.addEventListener("focusout", leave);
    return () => {
      loop.stop();
      resize.disconnect();
      parent.removeEventListener("pointerover", over);
      parent.removeEventListener("pointerleave", leave);
      parent.removeEventListener("focusin", focus);
      parent.removeEventListener("focusout", leave);
    };
  }, []);

  useEffect(() => sync.current(), [watch]);

  return <span ref={drop} className={liquid ? "flow lens" : "flow"} data-on="false" aria-hidden="true" />;
}
