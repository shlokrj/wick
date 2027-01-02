const MOST = 7;

type Point = { x: number; y: number; nx: number; ny: number };

/**
 * The edge of a capsule that behaves like the surface of water. Each point on
 * it can rise or sink, pulls on its neighbors, and is drawn back to rest.
 */
export class WaterEdge {
  readonly points: Point[];
  readonly height: Float32Array;
  private speed: Float32Array;

  constructor(
    private width: number,
    private tall: number,
    /** Space around the capsule for the water to rise into. */
    private room: number,
    count = 128,
  ) {
    this.points = Array.from({ length: count }, (_, index) => this.place(index / count));
    this.height = new Float32Array(count);
    this.speed = new Float32Array(count);
  }

  /** A quick push outward, or inward when negative, around one spot. */
  push(x: number, y: number, amount: number, reach = 30) {
    this.points.forEach((point, index) => {
      this.speed[index] += amount * near(point, x, y, reach);
    });
  }

  /** Moves forward by `seconds`. The water swells toward `pull`. Returns false once flat. */
  step(seconds: number, pull: { x: number; y: number } | null): boolean {
    const { height, speed, points } = this;
    const count = points.length;
    const steps = Math.max(1, Math.ceil(seconds / 0.004));
    const dt = seconds / steps;
    const force = points.map((point) => (pull ? 1500 * near(point, pull.x, pull.y, 26) : 0));
    for (let turn = 0; turn < steps; turn += 1) {
      for (let index = 0; index < count; index += 1) {
        const sides = height[(index + 1) % count] + height[(index + count - 1) % count];
        const bend = sides - 2 * height[index];
        speed[index] += (6000 * bend - 190 * height[index] - 8 * speed[index] + force[index]) * dt;
      }
      for (let index = 0; index < count; index += 1) {
        height[index] = Math.max(-MOST, Math.min(MOST, height[index] + speed[index] * dt));
      }
    }
    const moving = pull !== null || height.some((value, index) => Math.abs(value) > 0.03 || Math.abs(speed[index]) > 0.5);
    if (!moving) {
      height.fill(0);
      speed.fill(0);
    }
    return moving;
  }

  /** The edge as a smooth SVG path. */
  path(): string {
    const at = this.points.map(({ x, y, nx, ny }, index) => [
      x + nx * this.height[index],
      y + ny * this.height[index],
    ]);
    const middle = (index: number) => {
      const [ax, ay] = at[index % at.length];
      const [bx, by] = at[(index + 1) % at.length];
      return `${((ax + bx) / 2).toFixed(2)} ${((ay + by) / 2).toFixed(2)}`;
    };
    const curves = at.map((_, index) => {
      const [x, y] = at[(index + 1) % at.length];
      return `Q${x.toFixed(2)} ${y.toFixed(2)} ${middle(index + 1)}`;
    });
    return `M${middle(0)}${curves.join("")}Z`;
  }

  /** A point part of the way around, clockwise from the top left of the flat side. */
  private place(part: number): Point {
    const radius = this.tall / 2;
    const flat = this.width - this.tall;
    const turn = Math.PI * radius;
    let along = part * 2 * (flat + turn);
    const left = this.room + radius;
    const top = this.room;
    if (along < flat) {
      return { x: left + along, y: top, nx: 0, ny: -1 };
    }
    along -= flat;
    if (along < turn) {
      const angle = along / radius - Math.PI / 2;
      return round(left + flat, top + radius, radius, angle);
    }
    along -= turn;
    if (along < flat) {
      return { x: left + flat - along, y: top + this.tall, nx: 0, ny: 1 };
    }
    return round(left, top + radius, radius, (along - flat) / radius + Math.PI / 2);
  }
}

function round(x: number, y: number, radius: number, angle: number): Point {
  const nx = Math.cos(angle);
  const ny = Math.sin(angle);
  return { x: x + nx * radius, y: y + ny * radius, nx, ny };
}

function near(point: Point, x: number, y: number, reach: number): number {
  return Math.exp(-((point.x - x) ** 2 + (point.y - y) ** 2) / (2 * reach * reach));
}
