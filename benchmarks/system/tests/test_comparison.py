from __future__ import annotations

from copy import deepcopy
from typing import Any

import pytest

from wick_bench.comparison import (
    ComparisonError,
    compare_artifacts,
    render_comparison,
)
from wick_bench.schema import BenchmarkArtifact


def test_comparison_reports_cross_system_metric_deltas() -> None:
    baseline = _artifact()
    candidate_document = baseline.model_dump(mode="json")
    candidate_document["environment"]["git_commit"] = "candidate"
    run = candidate_document["runs"][0]
    run["insertion"]["records_per_second"] = 125.0
    run["insertion"]["build_and_flush_seconds"] = 1.6
    run["search"]["queries_per_second"] = 1200.0
    run["search"]["recall_at_k"] = 0.99
    run["search"]["client_latency"]["p50_ms"] = 0.8
    run["search"]["client_latency"]["p95_ms"] = 1.6
    run["search"]["client_latency"]["p99_ms"] = 2.4
    run["resources"]["peak_rss_bytes"] = 900
    run["resources"]["disk_bytes"] = 2200
    run["recovery"]["unclean_recovery_ms"] = 40.0
    candidate = BenchmarkArtifact.model_validate(candidate_document)

    report = compare_artifacts(baseline, candidate)

    assert report.workloads[0].recall_delta == pytest.approx(0.01)
    assert report.workloads[0].qps_delta_percent == pytest.approx(20.0)
    assert report.workloads[0].p95_delta_percent == pytest.approx(-20.0)
    rendered = render_comparison(report)
    assert "exact-cosine" in rendered
    assert "+0.0100" in rendered
    assert "+20.0%" in rendered
    assert "-20.0%" in rendered


@pytest.mark.parametrize(
    ("path", "value", "message"),
    [
        (("environment", "cpu"), "Different CPU", "environment cpu differs"),
        (("environment", "git_dirty"), True, "dirty worktree"),
        (("profile",), "full", "profile differs"),
        (("runs", 0, "dataset", "sha256"), "f" * 64, "dataset manifest differs"),
        (
            ("runs", 0, "workload", "top_k"),
            3,
            "workload configuration differs",
        ),
    ],
)
def test_comparison_rejects_incompatible_artifacts(
    path: tuple[str | int, ...],
    value: object,
    message: str,
) -> None:
    baseline = _artifact()
    candidate_document = deepcopy(baseline.model_dump(mode="json"))
    _set_path(candidate_document, path, value)
    candidate = BenchmarkArtifact.model_validate(candidate_document)

    with pytest.raises(ComparisonError, match=message):
        compare_artifacts(baseline, candidate)


def _artifact() -> BenchmarkArtifact:
    return BenchmarkArtifact.model_validate(
        {
            "schema_version": "2",
            "profile": "smoke",
            "status": "success",
            "environment": {
                "generated_at": "2026-07-27T12:00:00Z",
                "git_commit": "baseline",
                "git_dirty": False,
                "operating_system": "Darwin 25.5.0",
                "architecture": "arm64",
                "cpu": "Apple M3",
                "python_version": "3.12.13",
                "wick_version": "0.1.0-dev",
                "wick_binary_sha256": "a" * 64,
                "build_type": "Release",
                "compiler": "AppleClang 21.0.0",
            },
            "runs": [
                {
                    "workload": {
                        "name": "exact-cosine",
                        "dataset": {
                            "record_count": 100,
                            "query_count": 100,
                            "dimensions": 32,
                            "seed": 42,
                            "metric": "cosine",
                            "metadata_selectivity": 1.0,
                        },
                        "top_k": 5,
                        "index_type": "exact",
                        "workers": 2,
                        "batch_size": 32,
                        "warmup_queries": 10,
                    },
                    "dataset": {
                        "sha256": "b" * 64,
                        "record_count": 100,
                        "query_count": 100,
                        "dimensions": 32,
                        "seed": 42,
                        "metric": "cosine",
                        "metadata_selectivity": 1.0,
                        "eligible_records": 100,
                    },
                    "insertion": {
                        "records": 100,
                        "client_batches": 4,
                        "wall_seconds": 1.0,
                        "records_per_second": 100.0,
                        "build_and_flush_seconds": 2.0,
                    },
                    "search": {
                        "successful_queries": 100,
                        "failed_queries": 0,
                        "failure_messages": [],
                        "wall_seconds": 0.1,
                        "queries_per_second": 1000.0,
                        "recall_at_k": 0.98,
                        "client_latency": _latency(1.0, 2.0, 3.0),
                        "wick_latency": _latency(0.1, 0.2, 0.3),
                    },
                    "resources": {
                        "peak_rss_bytes": 1000,
                        "steady_rss_bytes": 800,
                        "disk_bytes": 2000,
                        "bytes_per_vector": 20.0,
                        "record_cache": {
                            "hits": 90,
                            "misses": 10,
                            "evictions": 0,
                            "dirty_flushes": 100,
                            "hit_rate": 0.9,
                        },
                    },
                    "recovery": {
                        "initial_startup_ms": 10.0,
                        "unclean_recovery_ms": 50.0,
                        "recovered_records": 100,
                        "previous_shutdown_clean": False,
                    },
                }
            ],
            "error": None,
        }
    )


def _latency(p50: float, p95: float, p99: float) -> dict[str, float | int]:
    return {
        "count": 100,
        "minimum_ms": p50 / 2,
        "mean_ms": p50,
        "p50_ms": p50,
        "p95_ms": p95,
        "p99_ms": p99,
        "maximum_ms": p99 * 1.2,
    }


def _set_path(
    document: dict[str, Any],
    path: tuple[str | int, ...],
    value: object,
) -> None:
    target: Any = document
    for part in path[:-1]:
        target = target[part]
    target[path[-1]] = value
