"use client";

import { useEffect, useId, useRef, type ReactNode } from "react";

import { createLoop, prefersStill, Spring } from "@/lib/spring";
import { WaterEdge } from "@/lib/wave";

import { Glass } from "./glass";

/** Space around the capsule that the water can rise into. */
const ROOM = 10;
const COLORS = ["pink", "blue", "green"] as const;
const REST_MS = 12_000;

/**
 * A capsule of clear water with colored light underneath. Its edge swells
 * toward the pointer, ripples when pressed, and lies flat when left alone.
 */
export function Water({ children, className }: { children: ReactNode; className: string }) {
  const id = `water-${useId().replace(/[^a-z0-9]/gi, "")}`;
  const box = useRef<HTMLDivElement>(null);

  useEffect(() => {
    const element = box.current!;
    const glass = element.querySelector<HTMLElement>(":scope > .water-glass")!;
    const svg = element.querySelector<SVGSVGElement>(":scope > svg")!;
    const shine = svg.querySelector("radialGradient")!;
    const lights = [...element.querySelectorAll<HTMLElement>(".water-light > span")];
    const still = prefersStill();
    // Each color follows at its own pace, so they pull apart and blend again.
    const places = lights.map((_, index) => new Spring(0, [70, 130, 48][index], [13, 19, 11][index]));
    let edge: WaterEdge;
    let width = 0;
    let pull: { x: number; y: number } | null = null;
    let last = performance.now();
    let drift = 0;

    function draw() {
      const path = edge.path();
      glass.style.clipPath = `path("${path}")`;
      svg.querySelectorAll("path").forEach((line) => line.setAttribute("d", path));
      places.forEach((place, index) => {
        const wave = Math.sin(drift * (0.5 + index * 0.13) + index * 2.1);
        lights[index].style.transform =
          `translate(${place.value + wave * 16}px, ${wave * 4}px) scale(${1 + wave * 0.1})`;
      });
    }

    function aim() {
      const middle = width / 2;
      const focus = pull ? pull.x - ROOM : middle;
      places.forEach((place, index) => {
        place.target = middle + (index - 1) * width * 0.3 + (focus - middle) * 0.5;
      });
    }

    const loop = createLoop((seconds) => {
      const waving = edge.step(seconds, pull);
      const moving = places.map((place) => place.step(seconds, 0.05)).some(Boolean);
      // The light slows to a stop when nobody has moved for a while.
      const left = 1 - (performance.now() - last) / REST_MS;
      drift += seconds * Math.min(1, Math.max(0, left) * 3);
      draw();
      return waving || moving || left > 0;
    });

    const resize = new ResizeObserver(() => {
      const next = element.offsetWidth;
      if (next === 0 || next === width) {
        return;
      }
      width = next;
      edge = new WaterEdge(width, element.offsetHeight, ROOM);
      svg.setAttribute("viewBox", `0 0 ${width + ROOM * 2} ${element.offsetHeight + ROOM * 2}`);
      aim();
      places.forEach((place) => place.jump(place.target));
      draw();
      if (!still) {
        loop.wake();
      }
    });
    resize.observe(element);

    function spot(event: PointerEvent) {
      const from = element.getBoundingClientRect();
      return { x: event.clientX - from.left + ROOM, y: event.clientY - from.top + ROOM };
    }
    function move(event: PointerEvent) {
      const { x, y } = spot(event);
      shine.setAttribute("cx", String(x));
      shine.setAttribute("cy", String(y));
      last = performance.now();
      const over = event.target instanceof Node && element.contains(event.target);
      if (over && !pull) {
        edge?.push(x, y, 130); // The pointer breaks the surface.
      }
      pull = over && event.pointerType !== "touch" ? { x, y } : null;
      aim();
      loop.wake();
    }
    function leave() {
      pull = null;
      aim();
      loop.wake();
    }
    function press(event: PointerEvent) {
      const { x, y } = spot(event);
      last = performance.now();
      edge?.push(x, y, -420, 24);
      loop.wake();
    }
    if (!still) {
      window.addEventListener("pointermove", move, { passive: true });
      document.documentElement.addEventListener("pointerleave", leave);
      element.addEventListener("pointerdown", press);
    }
    return () => {
      loop.stop();
      resize.disconnect();
      window.removeEventListener("pointermove", move);
      document.documentElement.removeEventListener("pointerleave", leave);
      element.removeEventListener("pointerdown", press);
    };
  }, []);

  return (
    <div ref={box} className={`water ${className}`}>
      <span className="water-light" aria-hidden="true">
        {COLORS.map((color) => <span key={color} className={color} />)}
      </span>
      <Glass className="water-glass" radius={38} bezel={32} bend={74} blur={3} />
      <svg className="water-rim" aria-hidden="true">
        <defs>
          <linearGradient id={`${id}-edge`} x1="0" y1="0" x2="0" y2="1">
            <stop offset="0" className="rim-top" />
            <stop offset="0.5" className="rim-side" />
            <stop offset="1" className="rim-side" />
          </linearGradient>
          <linearGradient id={`${id}-color`} x1="0" y1="0" x2="1" y2="0">
            {COLORS.map((color, index) => (
              <stop key={color} offset={0.15 + index * 0.35} className={color} />
            ))}
          </linearGradient>
          <linearGradient id={`${id}-low`} x1="0" y1="0" x2="0" y2="1">
            <stop offset="0.45" stopColor="#000" />
            <stop offset="0.95" stopColor="#fff" />
          </linearGradient>
          <mask id={`${id}-mask`} maskUnits="userSpaceOnUse" x="0" y="0" width="100%" height="100%">
            <rect width="100%" height="100%" fill={`url(#${id}-low)`} />
          </mask>
          <radialGradient id={`${id}-shine`} gradientUnits="userSpaceOnUse" cx="-300" cy="-300" r="130">
            <stop offset="0" className="rim-shine" />
            <stop offset="1" className="rim-shine" stopOpacity="0" />
          </radialGradient>
        </defs>
        <path stroke={`url(#${id}-edge)`} />
        {/* The lower edge gathers the light from below. */}
        <g mask={`url(#${id}-mask)`}>
          <path className="rim-color" stroke={`url(#${id}-color)`} />
        </g>
        <path stroke={`url(#${id}-shine)`} />
      </svg>
      {children}
    </div>
  );
}
