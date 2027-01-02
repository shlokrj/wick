import { describe, expect, it } from "vitest";

import { WaterEdge } from "./wave";

const FRAME = 1 / 60;

describe("WaterEdge", () => {
  it("starts as a flat capsule inside its room", () => {
    const edge = new WaterEdge(350, 56, 10);
    const xs = edge.points.map(({ x }) => x);
    const ys = edge.points.map(({ y }) => y);
    expect(Math.min(...ys)).toBeCloseTo(10);
    expect(Math.max(...ys)).toBeCloseTo(66);
    expect(Math.min(...xs)).toBeGreaterThanOrEqual(10);
    expect(Math.max(...xs)).toBeLessThanOrEqual(360);
  });

  it("swells toward the pointer and not far from it", () => {
    const edge = new WaterEdge(350, 56, 10);
    for (let frame = 0; frame < 60; frame += 1) {
      edge.step(FRAME, { x: 120, y: 20 });
    }
    const near = edge.points.findIndex(({ x, y }) => Math.abs(x - 120) < 4 && y === 10);
    const far = edge.points.findIndex(({ x, y }) => Math.abs(x - 300) < 4 && y === 66);
    expect(edge.height[near]).toBeGreaterThan(1);
    expect(Math.abs(edge.height[far])).toBeLessThan(0.5);
  });

  it("stays in bounds after hard pushes and then lies flat", () => {
    const edge = new WaterEdge(350, 56, 10);
    for (let push = 0; push < 20; push += 1) {
      edge.push(150, 30, 4000);
      edge.step(0.05, null);
      expect(Math.max(...edge.height.map(Math.abs))).toBeLessThanOrEqual(7);
    }
    let frames = 0;
    while (edge.step(FRAME, null)) {
      frames += 1;
      expect(frames).toBeLessThan(240);
    }
    expect(edge.height.every((value) => value === 0)).toBe(true);
  });
});
