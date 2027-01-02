"use client";

import type { SceneView } from "@/lib/scene";
import { useSetStage } from "@/lib/stage";

const ASIDE: SceneView = {
  shiftX: 0.42, shiftY: 0, zoom: 1.5, pitch: 0.2, split: 0, light: 0.8, path: 0, anchor: 0,
};
const HIDDEN: SceneView = { ...ASIDE, light: 0 };

/** Moves the cloud aside, so the code page itself can stay on the server. */
export function SetCodeStage() {
  useSetStage(ASIDE, HIDDEN);
  return null;
}
