/** One comparison the engine made: layer, paper, and the paper that led to it. */
export type TraceStep = [level: number, id: number, from: number];

export type SearchTrace = {
  compared: number;
  truncated: boolean;
  steps: TraceStep[];
};

export type PathSegment = {
  from: number;
  fromLevel: number;
  to: number;
  toLevel: number;
  /** When it appears, 0 to 1. Every layer gets an equal share. */
  order: number;
  /** True when it lies on the way to a result. */
  route: boolean;
};

/** Turn the engine's visit log into lines, marking the ones that led to results. */
export function buildPath(steps: TraceStep[], results: number[]): PathSegment[] {
  if (steps.length === 0) {
    return [];
  }
  const top = steps[0][0];
  const key = (level: number, id: number) => `${level}:${id}`;
  const parents = new Map<string, number>();
  const perLevel = new Map<number, TraceStep[]>();

  for (const step of steps) {
    const [level, id, from] = step;
    if (parents.has(key(level, id))) {
      continue;
    }
    parents.set(key(level, id), from);
    perLevel.set(level, [...(perLevel.get(level) ?? []), step]);
  }

  const route = new Set<string>();
  for (const result of results) {
    let id = result;
    let level = 0;
    while (level <= top && !route.has(key(level, id))) {
      const from = parents.get(key(level, id));
      if (from === undefined) {
        break;
      }
      route.add(key(level, id));
      if (from === id) {
        level += 1;
      } else {
        id = from;
      }
    }
  }

  const segments: PathSegment[] = [];
  const share = 1 / (top + 1);
  for (const [level, visits] of perLevel) {
    visits.forEach(([, id, from], index) => {
      const drop = from === id;
      if (drop && level === top) {
        return;
      }
      segments.push({
        from,
        fromLevel: drop ? level + 1 : level,
        to: id,
        toLevel: level,
        order: (top - level + index / visits.length) * share,
        route: route.has(key(level, id)),
      });
    });
  }
  return segments.sort((left, right) => left.order - right.order);
}
