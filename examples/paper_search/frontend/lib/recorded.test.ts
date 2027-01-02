import { existsSync } from "node:fs";
import { describe, expect, it } from "vitest";

import { RECORDED, suggest } from "./recorded";

describe("recorded searches", () => {
  it("has both files for every question", () => {
    RECORDED.questions.forEach((_, at) => {
      expect(existsSync(`public/demo/${at}.json`)).toBe(true);
      expect(existsSync(`public/demo/${at}.depths.json`)).toBe(true);
    });
  });

  it("suggests while a word is still being typed", () => {
    expect(suggest("rob")[0]).toMatch(/robot/i);
  });

  it("puts the question with the most shared words first", () => {
    expect(suggest("how do robots walk on the ground")[0]).toBe("Robots that walk on rough ground");
  });

  it("matches other endings of a word", () => {
    expect(suggest("predicted weather")[0]).toBe("Predicting the weather with neural networks");
  });

  it("offers nothing for words nobody recorded", () => {
    expect(suggest("zebra")).toEqual([]);
  });
});
