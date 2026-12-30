import { describe, expect, it } from "vitest";

import { parsePaperMap, mapPosition } from "./paper-map";
import { buildPath, type TraceStep } from "./search-path";

describe("buildPath", () => {
  const steps: TraceStep[] = [
    [1, 9, 9],
    [1, 4, 9],
    [1, 5, 9],
    [1, 9, 4],
    [0, 4, 4],
    [0, 7, 4],
    [0, 8, 4],
    [0, 2, 7],
  ];

  it("marks only the way from the entry point to the results", () => {
    const route = buildPath(steps, [2]).filter((segment) => segment.route);
    expect(route.map(({ from, fromLevel, to, toLevel }) => [from, fromLevel, to, toLevel])).toEqual(
      [
        [9, 1, 4, 1],
        [4, 1, 4, 0],
        [4, 0, 7, 0],
        [7, 0, 2, 0],
      ],
    );
  });

  it("draws upper layers before lower ones and skips repeat visits", () => {
    const path = buildPath(steps, [2]);
    expect(path).toHaveLength(6);
    for (const segment of path) {
      expect(segment.order >= 0.5).toBe(segment.toLevel === 0);
    }
  });

  it("handles a search with no trace", () => {
    expect(buildPath([], [1])).toEqual([]);
  });
});

describe("parsePaperMap", () => {
  function file(magic = "WICKMAP1") {
    const buffer = new ArrayBuffer(32);
    const view = new DataView(buffer);
    [...magic].forEach((letter, index) => view.setUint8(index, letter.charCodeAt(0)));
    view.setUint32(8, 2, true);
    view.setUint32(12, 1, true);
    view.setInt16(24, 32767, true);
    view.setInt16(26, -32767, true);
    view.setUint8(31, 2);
    return buffer;
  }

  it("reads positions and counts papers per layer", () => {
    const map = parsePaperMap(file(), ["cs.DB"]);
    expect(map.layerSizes).toEqual([2, 1, 1]);
    expect(mapPosition(map, 1)).toEqual([1, -1, 0]);
  });

  it("rejects files it does not understand", () => {
    expect(() => parsePaperMap(file("NOTAMAP1"), ["cs.DB"])).toThrow();
    expect(() => parsePaperMap(file(), ["cs.DB", "cs.AI"])).toThrow();
  });
});
