"use client";

import { useRef, useState, type KeyboardEvent } from "react";

import { CopyButton } from "./copy-button";
import { Glass } from "./glass";
import { useGlide } from "./use-glide";

const TABS = ["Python", "curl"] as const;

/** One search, as code that runs against the local services. */
export function UseIt({ query, topK, depth }: { query: string; topK: number; depth: number }) {
  const [at, setAt] = useState(0);
  const tabs = useRef<(HTMLButtonElement | null)[]>([]);
  const list = useRef<HTMLDivElement>(null);
  useGlide(list, at);
  const code = [python(query, topK, depth), curl(query, topK, depth)];

  function move(event: KeyboardEvent) {
    const step = { ArrowRight: 1, ArrowLeft: -1 }[event.key];
    if (step) {
      const next = (at + step + TABS.length) % TABS.length;
      setAt(next);
      tabs.current[next]?.focus();
    }
  }

  return (
    <div className="use">
      <div className="use-tools">
        <div ref={list} className="tabs" role="tablist" aria-label="Language" onKeyDown={move}>
          {TABS.map((name, index) => (
            <button
              key={name}
              ref={(button) => {
                tabs.current[index] = button;
              }}
              type="button"
              role="tab"
              id={`tab-${name}`}
              aria-controls={`code-${name}`}
              aria-selected={at === index}
              tabIndex={at === index ? 0 : -1}
              onClick={() => setAt(index)}
            >
              {name}
            </button>
          ))}
          <span className="tabs-thumb" aria-hidden="true">
            <Glass radius={18} bezel={12} bend={24} blur={0} fringe={false} />
          </span>
        </div>
        <CopyButton label="Copy code" text={() => code[at]} />
      </div>
      {/* Both stay in the same cell, so switching never changes the page height. */}
      <div className="use-code">
        {TABS.map((name, index) => (
          <pre
            key={name}
            role="tabpanel"
            id={`code-${name}`}
            aria-labelledby={`tab-${name}`}
            inert={at !== index}
            tabIndex={0}
          >
            <code translate="no">{code[index]}</code>
          </pre>
        ))}
      </div>
    </div>
  );
}

function python(query: string, topK: number, depth: number) {
  return `import httpx
from wick_client import WickClient

question = ${JSON.stringify(query)}
reply = httpx.post(
    "http://127.0.0.1:8000/embed",
    json={"text": question, "input_type": "query"},
)

with WickClient("http://127.0.0.1:8080") as wick:
    papers = wick.search(
        collection="papers",
        vector=reply.json()["embedding"],
        top_k=${topK},
        ef_search=${depth},
        include_metadata=True,
    )`;
}

function curl(query: string, topK: number, depth: number) {
  const body = JSON.stringify({ text: query, input_type: "query" }).replaceAll("'", "'\\''");
  return `# 1. Turn the question into a vector
curl -s http://127.0.0.1:8000/embed \\
  -H 'content-type: application/json' \\
  -d '${body}' |

# 2. Add the search settings
jq '{
  vector: .embedding,
  top_k: ${topK},
  ef_search: ${depth},
  include_metadata: true
}' |

# 3. Search wick
curl -s http://127.0.0.1:8080/v1/collections/papers/search \\
  -H 'content-type: application/json' \\
  -d @-`;
}
