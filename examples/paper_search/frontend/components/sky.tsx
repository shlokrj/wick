"use client";

import { useEffect, useRef, useState } from "react";

import { HOSTED_DEMO_CATALOG } from "@/lib/hosted-demo";
import { parsePaperMap, type PaperMap } from "@/lib/paper-map";
import { PaperScene, type SceneView } from "@/lib/scene";
import { buildPath } from "@/lib/search-path";
import { prefersStill } from "@/lib/spring";
import { useStage } from "@/lib/stage";
import { loadCatalog } from "@/lib/use-search";

import { useTheme } from "./theme-switch";

/** Every paper as a point. One cloud lives behind all pages and moves between them. */
export function Sky() {
  const theme = useTheme();
  const { view, small, response, hovered } = useStage();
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
    let drawing: PaperScene;
    try {
      drawing = new PaperScene(canvas.current, map, prefersStill(), (current) => {
        const goal = window.innerWidth < 900 ? views.current.small : views.current.view;
        const place = goal.anchor ? document.querySelector("[data-stage]") : null;
        current.aim(place ? fitTo(place.getBoundingClientRect(), goal) : goal);
        const tags = labels.current;
        if (tags) {
          const shown = Math.min(1, Math.max(0, current.split * 5 - 4));
          tags.style.opacity = String(shown);
          tags.style.visibility = shown ? "visible" : "hidden";
          if (shown) {
            for (const label of tags.children) {
              const tag = label as HTMLElement;
              tag.style.transform = `translateY(${current.layerTop(Number(tag.dataset.layer))}px)`;
            }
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
    if (!response) {
      return; // The last path fades out with the view instead of vanishing.
    }
    const found = response.results.flatMap(({ internalId }) => internalId ?? []);
    scene.current?.setPath(buildPath(response.trace?.steps ?? [], found), found);
  }, [response, map]);

  useEffect(() => {
    scene.current?.setHover(hovered);
  }, [hovered]);

  return (
    <div className="sky" aria-hidden="true">
      <canvas ref={canvas} />
      <div ref={labels} className="layer-tags">
        {map?.layerSizes.map((size, layer) => (
          <span key={layer} data-layer={layer}>
            {size.toLocaleString("en-US")} {size === 1 ? "paper" : "papers"}
          </span>
        ))}
      </div>
    </div>
  );
}

/** Frames the cloud inside a box on the page, which it then scrolls along with. */
function fitTo(box: DOMRect, view: SceneView): SceneView {
  const { innerWidth: width, innerHeight: height, scrollY } = window;
  return {
    ...view,
    shiftX: ((box.left + box.width / 2) / width) * 2 - 1 + (view.shiftX * box.width) / width,
    shiftY: 1 - ((box.top + scrollY + box.height / 2) / height) * 2,
    zoom: (view.zoom * Math.min(box.width, box.height)) / Math.min(width, height),
  };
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
