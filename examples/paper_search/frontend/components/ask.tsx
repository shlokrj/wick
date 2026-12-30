"use client";

import { useEffect, useRef, type FormEvent } from "react";

import { Glass } from "./glass";

/** The search box. It shows `query` until someone types over it. */
export function Ask({ query, onAsk }: { query: string; onAsk: (query: string) => void }) {
  const input = useRef<HTMLInputElement>(null);

  useEffect(() => {
    if (input.current) {
      input.current.value = query;
    }
  }, [query]);

  useEffect(() => {
    function focusSearch(event: KeyboardEvent) {
      const typing = event.target instanceof HTMLElement && event.target.matches("input, select");
      if (event.key === "/" && !typing && !event.metaKey && !event.ctrlKey) {
        event.preventDefault();
        input.current?.focus();
        input.current?.select();
      }
    }
    window.addEventListener("keydown", focusSearch);
    return () => window.removeEventListener("keydown", focusSearch);
  }, []);

  function submit(event: FormEvent) {
    event.preventDefault();
    const next = input.current?.value.trim() ?? "";
    if (next.length < 2) {
      input.current?.focus();
      return;
    }
    if (window.matchMedia("(pointer: coarse)").matches) {
      input.current?.blur(); // Closes a phone's keyboard, which covers the results.
    }
    onAsk(next);
  }

  return (
    <form role="search" onSubmit={submit}>
      <Glass className="ask" liquid radius={32} bezel={26} bend={84} blur={4}>
        <input
          ref={input}
          type="search"
          name="q"
          autoComplete="off"
          enterKeyHint="search"
          aria-label="Search papers"
          placeholder="Describe an idea or a problem…"
          defaultValue={query}
          maxLength={1000}
        />
        <button type="submit">Search</button>
      </Glass>
    </form>
  );
}
