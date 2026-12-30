"use client";

import { useRef, useSyncExternalStore } from "react";

import { prefersStill } from "@/lib/spring";

import { Glass } from "./glass";
import { useGlide } from "./use-glide";

export const THEME_KEY = "wick.theme";
export type Theme = "dark" | "light";

function subscribe(notify: () => void) {
  const observer = new MutationObserver(notify);
  observer.observe(document.documentElement, { attributeFilter: ["data-theme"] });
  return () => observer.disconnect();
}

export function useTheme(): Theme {
  return useSyncExternalStore(
    subscribe,
    () => (document.documentElement.dataset.theme === "light" ? "light" : "dark"),
    () => "dark",
  );
}

export function ThemeSwitch() {
  const theme = useTheme();
  const button = useRef<HTMLButtonElement>(null);
  useGlide(button, theme === "light" ? 1 : 0);

  function apply() {
    const next: Theme = theme === "dark" ? "light" : "dark";
    document.documentElement.dataset.theme = next;
    document
      .querySelectorAll('meta[name="theme-color"]')
      .forEach((meta) => meta.setAttribute("content", next === "light" ? "#ffffff" : "#000000"));
    try {
      window.localStorage.setItem(THEME_KEY, next);
    } catch {
      // Private windows may refuse storage. The switch still works.
    }
  }

  /** The new theme spreads out from the switch. */
  function flip() {
    if (!document.startViewTransition || prefersStill()) {
      apply();
      return;
    }
    const box = button.current!.getBoundingClientRect();
    const x = box.left + box.width / 2;
    const y = box.top + box.height / 2;
    const reach = Math.hypot(Math.max(x, window.innerWidth - x), Math.max(y, window.innerHeight - y));
    document.startViewTransition(apply).ready.then(
      () =>
        document.documentElement.animate(
          { clipPath: [`circle(0 at ${x}px ${y}px)`, `circle(${reach}px at ${x}px ${y}px)`] },
          {
            duration: 650,
            easing: "cubic-bezier(0.4, 0, 0.1, 1)",
            pseudoElement: "::view-transition-new(root)",
          },
        ),
      () => {}, // Skipped, for example in a hidden tab. The theme has still changed.
    );
  }

  return (
    <button
      ref={button}
      type="button"
      role="switch"
      aria-checked={theme === "light"}
      aria-label="Light mode"
      className="theme-switch"
      onClick={flip}
    >
      <svg viewBox="0 0 24 24" aria-hidden="true">
        <path d="M19 14.5A7.5 7.5 0 0 1 9.5 5a7.5 7.5 0 1 0 9.5 9.5Z" />
      </svg>
      <svg viewBox="0 0 24 24" aria-hidden="true">
        <circle cx="12" cy="12" r="4" />
        <path d="M12 3v2M12 19v2M3 12h2M19 12h2M5.6 5.6 7 7M17 17l1.4 1.4M5.6 18.4 7 17M17 7l1.4-1.4" />
      </svg>
      <span className="theme-thumb">
        <Glass radius={15} bezel={10} bend={20} blur={0} fringe={false} />
      </span>
    </button>
  );
}
