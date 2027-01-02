"use client";

import { useEffect, useId, useRef } from "react";

import { createLoop, prefersStill, Spring } from "@/lib/spring";

/**
 * A droplet that flows between the `data-flow` items beside it. Its front edge
 * is quicker than its back, so it stretches on the way and settles on arrival.
 * With nothing under the pointer it rests on the current item, or fades.
 * When `liquid`, a second drop trails behind and melts back into the first.
 */
export function Flow({ watch, liquid = false }: { watch?: unknown; liquid?: boolean }) {
  const drop = useRef<HTMLSpanElement>(null);
  const trail = useRef<HTMLSpanElement>(null);
  const goo = `goo-${useId().replace(/[^a-z0-9]/gi, "")}`;
  const sync = useRef(() => {});

  useEffect(() => {
    const element = drop.current;
    const parent = liquid ? element?.parentElement?.parentElement : element?.parentElement;
    if (!element || !parent) {
      return;
    }
    const still = prefersStill();
    // left, right, top, bottom
    const edges = [0, 1, 2, 3].map(() => new Spring(0, 520, 38));
    // The center and width of the drop that trails.
    const tail = [new Spring(0, 150, 19), new Spring(0, 150, 24)];
    let item: HTMLElement | null = null;
    let shown = false;

    function draw() {
      const [left, right, top, bottom] = edges.map(({ value }) => value);
      element!.style.width = `${Math.max(right - left, 0)}px`;
      element!.style.height = `${Math.max(bottom - top, 0)}px`;
      element!.style.transform = `translate(${left}px, ${top}px)`;
      if (trail.current) {
        const [center, width] = tail.map(({ value }) => value);
        // It thins as it stretches away, like the neck of a falling drop.
        const away = Math.min(1, Math.abs(center - (left + right) / 2) / 90);
        const tall = (bottom - top) * (1 - 0.45 * away);
        const wide = Math.max(tall, width * (1 - 0.5 * away));
        trail.current.style.width = `${wide}px`;
        trail.current.style.height = `${tall}px`;
        trail.current.style.transform = `translate(${center - wide / 2}px, ${(top + bottom - tall) / 2}px)`;
      }
    }

    function measure() {
      if (!item?.isConnected) {
        return;
      }
      const box = item.getBoundingClientRect();
      const from = parent!.getBoundingClientRect();
      [box.left - from.left, box.right - from.left, box.top - from.top, box.bottom - from.top]
        .forEach((value, index) => (edges[index].target = value));
      tail[0].target = (box.left + box.right) / 2 - from.left;
      tail[1].target = box.width;
    }

    const loop = createLoop((seconds) => {
      measure();
      const moving = [...edges, ...tail].map((edge) => edge.step(seconds, 0.05));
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
          [...edges, ...tail].forEach((edge) => edge.jump(edge.target));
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

    const resting = () => parent.querySelector<HTMLElement>("[data-flow][aria-current], [data-flow][aria-selected=true]");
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
  }, [liquid]);

  useEffect(() => sync.current(), [watch]);

  const main = <span ref={drop} className="flow" data-on="false" aria-hidden="true" />;
  if (!liquid) {
    return main;
  }
  return (
    <span className="goo" style={{ filter: `url(#${goo}) var(--drop-glow)` }} aria-hidden="true">
      {main}
      <span ref={trail} className="flow-trail" />
      <svg width="0" height="0">
        {/* Blurring the two drops and keeping only the dense part joins them like water. */}
        <filter id={goo} x="-20%" y="-60%" width="140%" height="220%" colorInterpolationFilters="sRGB">
          <feGaussianBlur stdDeviation="5" />
          <feColorMatrix values="1 0 0 0 0  0 1 0 0 0  0 0 1 0 0  0 0 0 22 -10" result="shape" />
          <feGaussianBlur in="shape" stdDeviation="3.5" result="dome" />
          <feSpecularLighting in="dome" surfaceScale="4" specularConstant="0.9" specularExponent="26" lightingColor="#fff">
            <feDistantLight azimuth="250" elevation="38" />
          </feSpecularLighting>
          <feComposite in2="shape" operator="in" result="wet" />
          <feFlood className="goo-body" />
          <feComposite in2="shape" operator="in" result="body" />
          <feMerge>
            <feMergeNode in="body" />
            <feMergeNode in="wet" />
          </feMerge>
        </filter>
      </svg>
    </span>
  );
}
