"use client";

import { useEffect, useId, useRef, useState, type FormEvent, type KeyboardEvent } from "react";

import { suggest } from "@/lib/recorded";

import { Flow } from "./flow";
import { Glass } from "./glass";

type AskProps = {
  /** The search on screen. The box shows it until someone types over it. */
  query: string;
  /** Offer recorded questions while typing, since only those have results. */
  demo: boolean;
  onAsk: (query: string) => void;
};

export function Ask({ query, demo, onAsk }: AskProps) {
  const id = useId();
  const input = useRef<HTMLInputElement>(null);
  const [text, setText] = useState("");
  const [open, setOpen] = useState(false);
  const [active, setActive] = useState(0);
  const choices = demo && open ? suggest(text) : [];
  const empty = demo && open && choices.length === 0;

  useEffect(() => {
    if (input.current) {
      input.current.value = query;
    }
  }, [query]);

  useEffect(() => {
    function focusSearch(event: globalThis.KeyboardEvent) {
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

  function choose(next: string) {
    setOpen(false);
    if (input.current) {
      input.current.value = next;
    }
    if (window.matchMedia("(pointer: coarse)").matches) {
      input.current?.blur(); // Closes a phone's keyboard, which covers the results.
    }
    onAsk(next);
  }

  function submit(event: FormEvent) {
    event.preventDefault();
    const typed = input.current?.value.trim() ?? "";
    if (typed.length < 2) {
      input.current?.focus();
      return;
    }
    if (!demo) {
      choose(typed);
      return;
    }
    const best = open ? choices[active] : suggest(typed)[0];
    if (best) {
      choose(best);
    } else {
      setText(typed);
      setOpen(true);
    }
  }

  function steer(event: KeyboardEvent) {
    if (!demo) {
      return;
    }
    if (event.key === "Escape" && open) {
      event.preventDefault();
      setOpen(false);
    } else if (event.key === "ArrowDown" && !open) {
      event.preventDefault();
      setText("");
      setActive(0);
      setOpen(true);
    } else if ((event.key === "ArrowDown" || event.key === "ArrowUp") && choices.length > 0) {
      event.preventDefault();
      const step = event.key === "ArrowDown" ? 1 : -1;
      setActive((active + step + choices.length) % choices.length);
    }
  }

  return (
    <form role="search" onSubmit={submit} onBlur={() => setOpen(false)}>
      <Glass className="ask" radius={32} bezel={26} bend={84} blur={4}>
        <input
          ref={input}
          type="search"
          name="q"
          autoComplete="off"
          enterKeyHint="search"
          aria-label="Search papers"
          placeholder={demo ? "Try robots or images…" : "Describe an idea or a problem…"}
          defaultValue={query}
          maxLength={1000}
          {...(demo
            ? {
                role: "combobox",
                "aria-autocomplete": "list" as const,
                "aria-expanded": choices.length > 0,
                "aria-controls": `${id}-list`,
                "aria-activedescendant": choices.length > 0 ? `${id}-${active}` : undefined,
              }
            : {})}
          onKeyDown={steer}
          onChange={(event) => {
            setText(event.target.value);
            setActive(0);
            setOpen(event.target.value.trim().length > 0);
          }}
        />
        <button type="submit">Search</button>
      </Glass>
      {choices.length > 0 || empty ? (
        // Keeps focus in the box while an option is pressed.
        <div className="choices" onPointerDown={(event) => event.preventDefault()}>
          {empty ? (
            <p role="status">The demo has no search like that. Try robots or images.</p>
          ) : (
            <>
              <Flow watch={`${active} ${choices.join()}`} />
              <ul id={`${id}-list`} role="listbox" aria-label="Recorded searches">
                {choices.map((choice, index) => (
                  <li
                    key={choice}
                    id={`${id}-${index}`}
                    role="option"
                    data-flow
                    aria-selected={index === active}
                    onPointerEnter={() => setActive(index)}
                    onClick={() => choose(choice)}
                  >
                    {choice}
                  </li>
                ))}
              </ul>
            </>
          )}
        </div>
      ) : null}
    </form>
  );
}
