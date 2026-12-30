"use client";

import type { FormEvent, Ref } from "react";

import { Glass } from "./glass";

type AskProps = {
  ref: Ref<HTMLInputElement>;
  value: string;
  onChange: (value: string) => void;
  onAsk: () => void;
};

/** The search box. The hero and the results share one, with the same text. */
export function Ask({ ref, value, onChange, onAsk }: AskProps) {
  return (
    <form
      role="search"
      onSubmit={(event: FormEvent) => {
        event.preventDefault();
        onAsk();
      }}
    >
      <Glass className="ask" radius={32} bezel={22} bend={60} blur={3}>
        <input
          ref={ref}
          type="search"
          name="q"
          autoComplete="off"
          enterKeyHint="search"
          aria-label="Search papers"
          placeholder="Describe an idea or a problem…"
          value={value}
          maxLength={1000}
          onChange={(event) => onChange(event.target.value)}
        />
        <button type="submit">Search</button>
      </Glass>
    </form>
  );
}
