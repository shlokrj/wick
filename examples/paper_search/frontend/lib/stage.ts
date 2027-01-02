"use client";

import { useEffect, useSyncExternalStore } from "react";

import type { SceneView } from "./scene";
import type { SearchResponse } from "./types";

/** What a page asks the cloud to show. The cloud itself outlives every page. */
export type Stage = {
  /** Where the camera rests on wide screens, and on small ones. */
  view: SceneView;
  small: SceneView;
  /** The narrowest window that counts as wide. */
  wide: number;
  response: SearchResponse | null;
  /** The paper to circle, by its position in the collection. */
  hovered: number | null;
};

const EMPTY: SceneView = {
  shiftX: 0.42, shiftY: 0, zoom: 1.2, pitch: 0.35, split: 0, light: 0, path: 0, anchor: 0,
};
const START: Stage = { view: EMPTY, small: EMPTY, wide: 900, response: null, hovered: null };
const listeners = new Set<() => void>();
let current = START;

function subscribe(notify: () => void) {
  listeners.add(notify);
  return () => listeners.delete(notify);
}

export function useStage(): Stage {
  return useSyncExternalStore(subscribe, () => current, () => START);
}

/** Points the cloud at this page. */
export function useSetStage(
  view: SceneView,
  small: SceneView,
  response: SearchResponse | null = null,
  hovered: number | null = null,
  wide = 900,
) {
  useEffect(() => {
    current = { view, small, wide, response, hovered };
    listeners.forEach((notify) => notify());
  }, [view, small, wide, response, hovered]);
}
