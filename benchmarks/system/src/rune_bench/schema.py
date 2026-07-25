from __future__ import annotations

from datetime import datetime
from enum import StrEnum
from typing import Literal

from pydantic import BaseModel, ConfigDict, Field, model_validator


class RuneBenchModel(BaseModel):
    model_config = ConfigDict(extra="forbid", frozen=True)


class DistanceMetric(StrEnum):
    COSINE = "cosine"
    EUCLIDEAN = "euclidean"
    DOT_PRODUCT = "dot_product"


class DatasetConfig(RuneBenchModel):
    record_count: int = Field(ge=1, le=10_000_000)
    query_count: int = Field(ge=1, le=100_000)
    dimensions: int = Field(ge=1, le=16_384)
    seed: int = Field(ge=0, le=(1 << 64) - 1)
    metric: DistanceMetric
    metadata_selectivity: float = Field(gt=0.0, le=1.0)


class HnswConfig(RuneBenchModel):
    m: int = Field(default=16, ge=2, le=64)
    ef_construction: int = Field(default=200, ge=2, le=4096)
    ef_search: int = Field(default=64, ge=1, le=4096)
    seed: int = Field(default=42, ge=0, le=(1 << 64) - 1)

    @model_validator(mode="after")
    def construction_breadth_covers_m(self) -> HnswConfig:
        if self.ef_construction < self.m:
            raise ValueError("ef_construction must be at least m")
        return self


class WorkloadConfig(RuneBenchModel):
    name: str = Field(pattern=r"^[a-z0-9][a-z0-9-]{0,63}$")
    dataset: DatasetConfig
    top_k: int = Field(ge=1, le=1000)
    index_type: Literal["exact", "hnsw"] = "hnsw"
    hnsw: HnswConfig = HnswConfig()
    workers: int = Field(default=1, ge=1, le=256)
    batch_size: int = Field(default=32, ge=1, le=1000)
    warmup_queries: int = Field(default=10, ge=0)
    startup_timeout_seconds: float = Field(default=15.0, gt=0.0, le=300.0)
    request_timeout_seconds: float = Field(default=30.0, gt=0.0, le=300.0)
    memory_sample_interval_ms: int = Field(default=10, ge=1, le=1000)

    @model_validator(mode="after")
    def validate_workload_shape(self) -> WorkloadConfig:
        eligible_records = max(
            1, round(self.dataset.record_count * self.dataset.metadata_selectivity)
        )
        if self.top_k > eligible_records:
            raise ValueError("top_k exceeds records eligible for the metadata filter")
        if self.workers > self.dataset.query_count:
            raise ValueError("workers must not exceed query_count")
        return self


class BenchmarkProfile(RuneBenchModel):
    schema_version: Literal["1"]
    name: str = Field(pattern=r"^[a-z0-9][a-z0-9-]{0,63}$")
    workloads: list[WorkloadConfig] = Field(min_length=1)


class DatasetManifest(RuneBenchModel):
    sha256: str = Field(pattern=r"^[0-9a-f]{64}$")
    record_count: int
    query_count: int
    dimensions: int
    seed: int
    metric: DistanceMetric
    metadata_selectivity: float
    eligible_records: int


class EnvironmentManifest(RuneBenchModel):
    generated_at: datetime
    git_commit: str
    git_dirty: bool
    operating_system: str
    architecture: str
    cpu: str
    python_version: str
    rune_version: str
    rune_binary_sha256: str = Field(pattern=r"^[0-9a-f]{64}$")
    build_type: str
    compiler: str


class LatencySummary(RuneBenchModel):
    count: int = Field(ge=0)
    minimum_ms: float | None
    mean_ms: float | None
    p50_ms: float | None
    p95_ms: float | None
    p99_ms: float | None
    maximum_ms: float | None


class InsertionMetrics(RuneBenchModel):
    records: int
    client_batches: int
    wall_seconds: float
    records_per_second: float
    build_and_flush_seconds: float


class SearchMetrics(RuneBenchModel):
    successful_queries: int
    failed_queries: int
    failure_messages: list[str]
    wall_seconds: float
    queries_per_second: float
    recall_at_k: float
    client_latency: LatencySummary
    rune_latency: LatencySummary


class RecordCacheMetrics(RuneBenchModel):
    hits: int
    misses: int
    evictions: int
    dirty_flushes: int
    hit_rate: float


class ResourceMetrics(RuneBenchModel):
    peak_rss_bytes: int
    steady_rss_bytes: int
    disk_bytes: int
    bytes_per_vector: float
    record_cache: RecordCacheMetrics


class RecoveryMetrics(RuneBenchModel):
    initial_startup_ms: float
    unclean_recovery_ms: float
    recovered_records: int
    previous_shutdown_clean: bool


class BenchmarkRunResult(RuneBenchModel):
    workload: WorkloadConfig
    dataset: DatasetManifest
    insertion: InsertionMetrics
    search: SearchMetrics
    resources: ResourceMetrics
    recovery: RecoveryMetrics


class BenchmarkArtifact(RuneBenchModel):
    schema_version: Literal["1"]
    profile: str
    status: Literal["success", "failed"]
    environment: EnvironmentManifest
    runs: list[BenchmarkRunResult]
    error: str | None = None

    @model_validator(mode="after")
    def match_status_and_error(self) -> BenchmarkArtifact:
        if self.status == "success" and self.error is not None:
            raise ValueError("successful artifacts must not contain an error")
        if self.status == "failed" and not self.error:
            raise ValueError("failed artifacts must contain an error")
        return self
