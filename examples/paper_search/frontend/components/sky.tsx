"use client";

import { useEffect, useRef, useState } from "react";

import { HOSTED_DEMO_CATALOG, type SearchResponse } from "@/lib/hosted-demo";
import { parsePaperMap, type PaperMap } from "@/lib/paper-map";
import { PaperScene, type SceneView } from "@/lib/scene";
import { buildPath } from "@/lib/search-path";
import { loadCatalog } from "@/lib/use-search";

import { useTheme } from "./theme-switch";

type SkyProps = {
  className: string;
  /** Where the camera rests on wide screens, and on small ones. */
  view: SceneView;
  small: SceneView;
  response: SearchResponse | null;
  /** The paper to circle, by its position in the collection. */
  hovered?: number | null;
  /** Name each layer with its size. For the view that pulls them apart. */
  tags?: boolean;
};

/** Every paper as a point, with the path the last search took. */
export function Sky({ className, view, small, response, hovered = null, tags = false }: SkyProps) {
  const theme = useTheme();
  const canvas = useRef<HTMLCanvasElement>(null);
  const labels = useRef<HTMLDivElement>(null);
  const scene = useRef<PaperScene | null>(null);
  const views = useRef({ view, small });
  const [map, setMap] = useState<PaperMap | null>(null);

  useEffect(() => {
    let live = true;
    void loadMap().then((papers) => {
      if (live) {
        setMap(papers);
      }
    });
    return () => {
      live = false;
    };
  }, []);

  useEffect(() => {
    views.current = { view, small };
  }, [view, small]);

  useEffect(() => {
    if (!map || !canvas.current) {
      return;
    }
    const still = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
    let drawing: PaperScene;
    try {
      drawing = new PaperScene(canvas.current, map, still, (current) => {
        current.aim(window.innerWidth < 900 ? views.current.small : views.current.view);
        if (labels.current) {
          labels.current.style.opacity = String(Math.max(0, current.split * 4 - 3));
          for (const label of labels.current.children) {
            const tag = label as HTMLElement;
            tag.style.transform = `translateY(${current.layerTop(Number(tag.dataset.layer))}px)`;
          }
        }
      });
    } catch {
      return; // Without WebGL the page still searches.
    }
    scene.current = drawing;
    return () => {
      drawing.destroy();
      scene.current = null;
    };
  }, [map]);

  useEffect(() => {
    scene.current?.setDark(theme === "dark");
  }, [theme, map]);

  useEffect(() => {
    const found = response?.results.flatMap(({ internalId }) => internalId ?? []) ?? [];
    scene.current?.setPath(buildPath(response?.trace?.steps ?? [], found), found);
  }, [response, map]);

  useEffect(() => {
    scene.current?.setHover(hovered);
  }, [hovered]);

  return (
    <div className={className} aria-hidden="true">
      <canvas ref={canvas} />
      {tags ? (
        <div ref={labels} className="layer-tags">
          {map?.layerSizes.map((size, layer) => (
            <span key={layer} data-layer={layer}>
              {size.toLocaleString("en-US")} {size === 1 ? "paper" : "papers"}
            </span>
          ))}
        </div>
      ) : null}
    </div>
  );
}

/** The map only fits the collection it was made from. */
async function loadMap(): Promise<PaperMap | null> {
  try {
    const [catalog, rows, fields] = await Promise.all([
      loadCatalog(),
      fetch("/papers.map"),
      fetch("/papers.json"),
    ]);
    if (!rows.ok || !fields.ok) {
      return null;
    }
    const map = parsePaperMap(await rows.arrayBuffer(), (await fields.json()) as string[]);
    return map.count === (catalog ?? HOSTED_DEMO_CATALOG).records ? map : null;
  } catch {
    return null;
  }
}
