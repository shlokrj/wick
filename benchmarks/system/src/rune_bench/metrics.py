from __future__ import annotations

from collections.abc import Iterable, Sequence
from math import ceil

from rune_bench.schema import LatencySummary


def latency_summary(samples_ms: Iterable[float]) -> LatencySummary:
    samples = sorted(float(sample) for sample in samples_ms)
    if any(sample < 0.0 for sample in samples):
        raise ValueError("latency samples must be non-negative")
    if not samples:
        return LatencySummary(
            count=0,
            minimum_ms=None,
            mean_ms=None,
            p50_ms=None,
            p95_ms=None,
            p99_ms=None,
            maximum_ms=None,
        )

    count = len(samples)
    return LatencySummary(
        count=count,
        minimum_ms=samples[0],
        mean_ms=sum(samples) / count,
        p50_ms=_nearest_rank(samples, 0.50) if count >= 2 else None,
        p95_ms=_nearest_rank(samples, 0.95) if count >= 20 else None,
        p99_ms=_nearest_rank(samples, 0.99) if count >= 100 else None,
        maximum_ms=samples[-1],
    )


def recall_at_k(
    expected: Sequence[Sequence[int]],
    actual: Sequence[Sequence[int]],
) -> float:
    if len(expected) != len(actual):
        raise ValueError("expected and actual query counts differ")
    if not expected:
        raise ValueError("recall requires at least one query")

    recalls: list[float] = []
    for expected_neighbors, actual_neighbors in zip(expected, actual, strict=True):
        if not expected_neighbors:
            raise ValueError("ground truth must contain at least one neighbor")
        if len(actual_neighbors) > len(expected_neighbors):
            raise ValueError("actual results exceed the requested top_k")
        matches = len(set(expected_neighbors).intersection(actual_neighbors))
        recalls.append(matches / len(expected_neighbors))
    return sum(recalls) / len(recalls)


def _nearest_rank(samples: Sequence[float], percentile: float) -> float:
    rank = max(1, ceil(percentile * len(samples)))
    return samples[rank - 1]
