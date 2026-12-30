"use client";

import { useLayoutEffect, useRef, useState, type RefObject } from "react";

import { prefersStill } from "./spring";

/**
 * Carries the search box from where it was to where it is now, while the
 * `.passing` words around it fade out from their old places.
 */
export function useCarry(main: RefObject<HTMLElement | null>, asked: boolean) {
  const before = useRef<{ asked: boolean; box: number; words: number[] } | null>(null);

  useLayoutEffect(() => {
    const page = main.current;
    const form = page?.querySelector("form");
    if (!page || !form) {
      return;
    }
    const words = [...page.querySelectorAll<HTMLElement>(".passing")];
    const last = before.current;
    if (last && last.asked !== asked) {
      words.forEach((word, index) => {
        word.style.top = asked ? `${last.words[index]}px` : "";
      });
      if (!prefersStill()) {
        const limit = window.innerHeight;
        const far = Math.max(-limit, Math.min(limit, last.box - form.offsetTop));
        form.animate(
          { transform: [`translateY(${far}px)`, "none"] },
          { duration: 620, easing: "cubic-bezier(0.3, 1.12, 0.3, 1)" },
        );
      }
    }
    const note = () => {
      before.current = {
        asked,
        box: form.offsetTop,
        words: asked ? (before.current?.words ?? []) : words.map((word) => word.offsetTop),
      };
    };
    note();
    const resize = new ResizeObserver(note);
    resize.observe(page);
    return () => resize.disconnect();
  }, [main, asked]);
}

/** Rows that stay slide to their new rank. Returns the turn of each new one. */
export function useReorder(list: RefObject<HTMLElement | null>, ids: string[]) {
  const [seen, setSeen] = useState({ key: "", ids: [] as string[], turns: new Map<string, number>() });
  const tops = useRef(new Map<string, number>());
  const key = ids.join();
  if (seen.key !== key) {
    const fresh = ids.filter((id) => !seen.ids.includes(id));
    setSeen({ key, ids, turns: new Map(fresh.map((id, index) => [id, Math.min(index, 9)])) });
  }

  useLayoutEffect(() => {
    const next = new Map<string, number>();
    for (const row of list.current?.querySelectorAll<HTMLElement>("[data-id]") ?? []) {
      const id = row.dataset.id!;
      const last = tops.current.get(id);
      next.set(id, row.offsetTop);
      if (last !== undefined && last !== row.offsetTop && !prefersStill()) {
        row.animate(
          { transform: [`translateY(${last - row.offsetTop}px)`, "none"] },
          { duration: 420, easing: "cubic-bezier(0.16, 1, 0.3, 1)" },
        );
      }
    }
    tops.current = next;
  }, [list, key]);

  return seen.turns;
}
