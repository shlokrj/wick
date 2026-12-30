"use client";

import { useEffect, useState } from "react";

/** Both labels share one cell, so the button never changes width. */
export function CopyButton({ label, text }: { label: string; text: () => string }) {
  const [state, setState] = useState<"ready" | "done" | "failed">("ready");
  useEffect(() => {
    if (state === "ready") {
      return;
    }
    const timer = window.setTimeout(() => setState("ready"), 2000);
    return () => window.clearTimeout(timer);
  }, [state]);

  const labels = { ready: label, done: "Copied", failed: "Copy failed" };
  return (
    <button
      type="button"
      className="copy"
      onClick={() =>
        navigator.clipboard.writeText(text()).then(
          () => setState("done"),
          () => setState("failed"),
        )
      }
    >
      {(Object.keys(labels) as (keyof typeof labels)[]).map((name) => (
        <span key={name} data-on={name === state || undefined} aria-hidden={name !== state}>
          {labels[name]}
        </span>
      ))}
      <span className="unseen" role="status">
        {state === "ready" ? "" : labels[state]}
      </span>
    </button>
  );
}
