"""Reproducible process-level benchmarks for Rune."""

from rune_bench.comparison import (
    ComparisonError,
    ComparisonReport,
    compare_artifacts,
    render_comparison,
)
from rune_bench.dataset import Dataset, exact_ground_truth, generate_dataset
from rune_bench.metrics import latency_summary, recall_at_k
from rune_bench.schema import BenchmarkProfile, WorkloadConfig

__all__ = [
    "BenchmarkProfile",
    "ComparisonError",
    "ComparisonReport",
    "Dataset",
    "WorkloadConfig",
    "compare_artifacts",
    "exact_ground_truth",
    "generate_dataset",
    "latency_summary",
    "recall_at_k",
    "render_comparison",
]
