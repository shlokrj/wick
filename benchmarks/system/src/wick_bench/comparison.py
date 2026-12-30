from __future__ import annotations

from dataclasses import dataclass

from wick_bench.schema import BenchmarkArtifact, BenchmarkRunResult


class ComparisonError(ValueError):
    pass


@dataclass(frozen=True)
class WorkloadComparison:
    workload: str
    recall_delta: float
    build_delta_percent: float | None
    insertion_rate_delta_percent: float | None
    qps_delta_percent: float | None
    p50_delta_percent: float | None
    p95_delta_percent: float | None
    p99_delta_percent: float | None
    peak_rss_delta_percent: float | None
    disk_delta_percent: float | None
    recovery_delta_percent: float | None


@dataclass(frozen=True)
class ComparisonReport:
    profile: str
    baseline_commit: str
    candidate_commit: str
    workloads: tuple[WorkloadComparison, ...]


def compare_artifacts(
    baseline: BenchmarkArtifact,
    candidate: BenchmarkArtifact,
) -> ComparisonReport:
    mismatches = _comparability_mismatches(baseline, candidate)
    if mismatches:
        details = "\n".join(f"- {mismatch}" for mismatch in mismatches)
        raise ComparisonError(f"artifacts are not comparable:\n{details}")

    candidate_by_name = {run.workload.name: run for run in candidate.runs}
    workloads = tuple(
        _compare_run(run, candidate_by_name[run.workload.name]) for run in baseline.runs
    )
    return ComparisonReport(
        profile=baseline.profile,
        baseline_commit=baseline.environment.git_commit,
        candidate_commit=candidate.environment.git_commit,
        workloads=workloads,
    )


def render_comparison(report: ComparisonReport) -> str:
    headers = (
        "workload",
        "recall",
        "build",
        "insert/s",
        "QPS",
        "P50",
        "P95",
        "P99",
        "peak RSS",
        "disk",
        "recovery",
    )
    rows = [
        (
            workload.workload,
            _format_recall(workload.recall_delta),
            _format_percent(workload.build_delta_percent),
            _format_percent(workload.insertion_rate_delta_percent),
            _format_percent(workload.qps_delta_percent),
            _format_percent(workload.p50_delta_percent),
            _format_percent(workload.p95_delta_percent),
            _format_percent(workload.p99_delta_percent),
            _format_percent(workload.peak_rss_delta_percent),
            _format_percent(workload.disk_delta_percent),
            _format_percent(workload.recovery_delta_percent),
        )
        for workload in report.workloads
    ]
    widths = [
        max(len(headers[index]), *(len(row[index]) for row in rows))
        for index in range(len(headers))
    ]
    table = [
        "  ".join(header.ljust(widths[index]) for index, header in enumerate(headers)),
        "  ".join("-" * width for width in widths),
    ]
    table.extend(
        "  ".join(value.ljust(widths[index]) for index, value in enumerate(row)) for row in rows
    )
    return "\n".join(
        [
            f"profile: {report.profile}",
            f"baseline: {report.baseline_commit}",
            f"candidate: {report.candidate_commit}",
            "",
            *table,
            "",
            "Positive recall, insertion, and QPS values are improvements.",
            "Negative latency, memory, disk, build, and recovery values are improvements.",
        ]
    )


def _comparability_mismatches(
    baseline: BenchmarkArtifact,
    candidate: BenchmarkArtifact,
) -> list[str]:
    mismatches: list[str] = []
    if baseline.status != "success":
        mismatches.append("baseline artifact did not complete successfully")
    if candidate.status != "success":
        mismatches.append("candidate artifact did not complete successfully")
    if baseline.profile != candidate.profile:
        mismatches.append(f"profile differs ({baseline.profile!r} vs {candidate.profile!r})")
    if baseline.environment.git_dirty:
        mismatches.append("baseline artifact was recorded from a dirty worktree")
    if candidate.environment.git_dirty:
        mismatches.append("candidate artifact was recorded from a dirty worktree")

    environment_fields = (
        "operating_system",
        "architecture",
        "cpu",
        "python_version",
        "build_type",
        "compiler",
    )
    for field in environment_fields:
        baseline_value = getattr(baseline.environment, field)
        candidate_value = getattr(candidate.environment, field)
        if baseline_value != candidate_value:
            mismatches.append(
                f"environment {field} differs ({baseline_value!r} vs {candidate_value!r})"
            )

    baseline_names = [run.workload.name for run in baseline.runs]
    candidate_names = [run.workload.name for run in candidate.runs]
    if baseline_names != candidate_names:
        mismatches.append(f"completed workloads differ ({baseline_names!r} vs {candidate_names!r})")
        return mismatches

    for baseline_run, candidate_run in zip(baseline.runs, candidate.runs, strict=True):
        name = baseline_run.workload.name
        if baseline_run.workload != candidate_run.workload:
            mismatches.append(f"workload configuration differs for {name!r}")
        if baseline_run.dataset != candidate_run.dataset:
            mismatches.append(f"dataset manifest differs for {name!r}")
    return mismatches


def _compare_run(
    baseline: BenchmarkRunResult,
    candidate: BenchmarkRunResult,
) -> WorkloadComparison:
    return WorkloadComparison(
        workload=baseline.workload.name,
        recall_delta=candidate.search.recall_at_k - baseline.search.recall_at_k,
        build_delta_percent=_relative_change(
            baseline.insertion.build_and_flush_seconds,
            candidate.insertion.build_and_flush_seconds,
        ),
        insertion_rate_delta_percent=_relative_change(
            baseline.insertion.records_per_second,
            candidate.insertion.records_per_second,
        ),
        qps_delta_percent=_relative_change(
            baseline.search.queries_per_second,
            candidate.search.queries_per_second,
        ),
        p50_delta_percent=_relative_change_optional(
            baseline.search.client_latency.p50_ms,
            candidate.search.client_latency.p50_ms,
        ),
        p95_delta_percent=_relative_change_optional(
            baseline.search.client_latency.p95_ms,
            candidate.search.client_latency.p95_ms,
        ),
        p99_delta_percent=_relative_change_optional(
            baseline.search.client_latency.p99_ms,
            candidate.search.client_latency.p99_ms,
        ),
        peak_rss_delta_percent=_relative_change(
            float(baseline.resources.peak_rss_bytes),
            float(candidate.resources.peak_rss_bytes),
        ),
        disk_delta_percent=_relative_change(
            float(baseline.resources.disk_bytes),
            float(candidate.resources.disk_bytes),
        ),
        recovery_delta_percent=_relative_change(
            baseline.recovery.unclean_recovery_ms,
            candidate.recovery.unclean_recovery_ms,
        ),
    )


def _relative_change_optional(
    baseline: float | None,
    candidate: float | None,
) -> float | None:
    if baseline is None or candidate is None:
        return None
    return _relative_change(baseline, candidate)


def _relative_change(baseline: float, candidate: float) -> float | None:
    if baseline == 0.0:
        return 0.0 if candidate == 0.0 else None
    return ((candidate - baseline) / baseline) * 100.0


def _format_percent(value: float | None) -> str:
    return "n/a" if value is None else f"{value:+.1f}%"


def _format_recall(value: float) -> str:
    return f"{value:+.4f}"
