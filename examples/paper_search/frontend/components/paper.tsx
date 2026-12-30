"use client";

import type { CSSProperties } from "react";

import { fieldColor, fieldName } from "@/lib/fields";
import type { SearchResult } from "@/lib/hosted-demo";

export function Paper({
  result,
  turn,
  onPoint,
}: {
  result: SearchResult;
  /** Its turn among the papers arriving together. */
  turn: number;
  onPoint: (on: boolean) => void;
}) {
  const { title, abstract, authors, field, url } = result.metadata;
  const names =
    authors.length > 3 ? `${authors.slice(0, 2).join(", ")} and others` : authors.join(", ");
  return (
    <li
      data-flow
      data-id={result.id}
      style={{ "--turn": turn } as CSSProperties}
      onPointerEnter={() => onPoint(true)}
      onPointerLeave={() => onPoint(false)}
      onFocus={() => onPoint(true)}
      onBlur={() => onPoint(false)}
    >
      <details>
        <summary>
          <span className="paper-title">{title}</span>
          <span className="paper-match">{Math.round(result.similarity * 100)}% match</span>
          <span className="paper-about">
            <i style={{ background: fieldColor(field) }} aria-hidden="true" />
            <span>{fieldName(field)}</span>
            <span className="paper-names">{names}</span>
          </span>
          <svg className="paper-toggle" viewBox="0 0 16 16" aria-hidden="true">
            <path d="m4 6 4 4 4-4" />
          </svg>
        </summary>
        <p>{abstract}</p>
        {url ? (
          <a href={url} target="_blank" rel="noreferrer">
            Read on arXiv
          </a>
        ) : null}
      </details>
    </li>
  );
}
