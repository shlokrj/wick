from __future__ import annotations

import pytest

from wick_bench.metrics import latency_summary, recall_at_k


def test_latency_summary_uses_nearest_rank_and_sample_thresholds() -> None:
    small = latency_summary([3.0, 1.0, 2.0])
    assert small.minimum_ms == 1.0
    assert small.mean_ms == 2.0
    assert small.p50_ms == 2.0
    assert small.p95_ms is None
    assert small.p99_ms is None
    assert small.maximum_ms == 3.0

    large = latency_summary(float(value) for value in range(1, 101))
    assert large.p50_ms == 50.0
    assert large.p95_ms == 95.0
    assert large.p99_ms == 99.0


def test_latency_summary_handles_no_samples_and_rejects_negative_values() -> None:
    assert latency_summary([]).count == 0
    with pytest.raises(ValueError, match="non-negative"):
        latency_summary([1.0, -1.0])


def test_recall_at_k_averages_queries() -> None:
    assert recall_at_k([[1, 2], [3, 4]], [[2, 5], [3, 4]]) == 0.75

    with pytest.raises(ValueError, match="query counts"):
        recall_at_k([[1]], [])
