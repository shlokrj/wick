/** A value that moves like something with weight, and can change its mind midway. */
export class Spring {
  velocity = 0;
  target: number;

  constructor(
    public value: number,
    private stiffness: number,
    private damping: number,
  ) {
    this.target = value;
  }

  jump(value: number) {
    this.value = this.target = value;
    this.velocity = 0;
  }

  /** Moves forward by `seconds`. Returns false once it has come to rest. */
  step(seconds: number, rest = 0.001): boolean {
    // Small steps keep stiff springs stable when a frame arrives late.
    const count = Math.max(1, Math.ceil(seconds / 0.008));
    const dt = seconds / count;
    for (let index = 0; index < count; index += 1) {
      const pull = (this.target - this.value) * this.stiffness;
      this.velocity += (pull - this.velocity * this.damping) * dt;
      this.value += this.velocity * dt;
    }
    if (Math.abs(this.velocity) < rest * 10 && Math.abs(this.target - this.value) < rest) {
      this.jump(this.target);
      return false;
    }
    return true;
  }
}

/** Runs a frame loop only while `step` returns true. */
export function createLoop(step: (seconds: number) => boolean) {
  let frame = 0;
  let last = 0;
  function tick(time: number) {
    const seconds = Math.min((time - last) / 1000, 0.05);
    last = time;
    frame = step(seconds) ? requestAnimationFrame(tick) : 0;
  }
  return {
    wake() {
      if (!frame) {
        last = performance.now();
        frame = requestAnimationFrame(tick);
      }
    },
    stop() {
      cancelAnimationFrame(frame);
      frame = 0;
    },
  };
}

export function prefersStill(): boolean {
  return window.matchMedia("(prefers-reduced-motion: reduce)").matches;
}
