import { describe, expect, it } from "vitest";

import { Spring } from "./spring";

function settle(spring: Spring, seconds: number) {
  let frames = 0;
  while (spring.step(seconds) && frames < 1000) {
    frames += 1;
  }
  return frames * seconds;
}

describe("Spring", () => {
  it("comes to rest exactly on its target", () => {
    const spring = new Spring(0, 400, 34);
    spring.target = 100;
    expect(settle(spring, 1 / 60)).toBeLessThan(1);
    expect(spring.value).toBe(100);
    expect(spring.velocity).toBe(0);
  });

  it("stays stable when frames arrive late", () => {
    const spring = new Spring(0, 700, 40);
    spring.target = 1;
    for (let frame = 0; frame < 60; frame += 1) {
      spring.step(0.05);
      expect(Math.abs(spring.value)).toBeLessThan(2);
    }
    expect(spring.value).toBeCloseTo(1);
  });

  it("keeps its speed when the target changes midway", () => {
    const spring = new Spring(0, 400, 34);
    spring.target = 100;
    for (let frame = 0; frame < 4; frame += 1) {
      spring.step(1 / 60);
    }
    const before = spring.velocity;
    spring.target = 0;
    spring.step(0.001);
    expect(spring.velocity).toBeGreaterThan(before * 0.8);
  });
});
