from __future__ import annotations

import math
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

from rune_client import Filter, RecordInput, RuneClient, RuneError

from rune_bench.dataset import Dataset, IntMatrix, exact_ground_truth, generate_dataset
from rune_bench.manifest import environment_manifest
from rune_bench.metrics import latency_summary, recall_at_k
from rune_bench.process import RuneProcess, reserve_local_port
from rune_bench.resources import RssSampler, allocated_directory_bytes
from rune_bench.schema import (
    BenchmarkArtifact,
    BenchmarkProfile,
    BenchmarkRunResult,
    InsertionMetrics,
    RecordCacheMetrics,
    RecoveryMetrics,
    ResourceMetrics,
    SearchMetrics,
    WorkloadConfig,
)


@dataclass(frozen=True, slots=True)
class QuerySample:
    query_index: int
    result_ids: list[int]
    client_latency_ms: float | None
    rune_latency_ms: float | None
    error: str | None


@dataclass(frozen=True, slots=True)
class WorkloadOutput:
    result: BenchmarkRunResult
    rune_version: str


class BenchmarkFailedError(RuntimeError):
    pass


def run_profile(
    *,
    profile: BenchmarkProfile,
    rune_binary: Path,
    output_path: Path,
    repository: Path,
    build_type: str,
    compiler: str,
) -> BenchmarkArtifact:
    completed: list[BenchmarkRunResult] = []
    rune_version = "unavailable"
    failure: str | None = None

    try:
        for workload in profile.workloads:
            output = run_workload(workload=workload, rune_binary=rune_binary)
            completed.append(output.result)
            rune_version = output.rune_version
    except Exception as error:
        failure = f"{type(error).__name__}: {error}"

    artifact = BenchmarkArtifact(
        schema_version="1",
        profile=profile.name,
        status="failed" if failure else "success",
        environment=environment_manifest(
            repository=repository,
            rune_binary=rune_binary,
            rune_version=rune_version,
            build_type=build_type,
            compiler=compiler,
        ),
        runs=completed,
        error=failure,
    )
    write_artifact(output_path, artifact)
    if failure:
        raise BenchmarkFailedError(f"{failure}; partial artifact: {output_path}")
    return artifact


def run_workload(*, workload: WorkloadConfig, rune_binary: Path) -> WorkloadOutput:
    dataset = generate_dataset(workload.dataset)
    filtered = workload.dataset.metadata_selectivity < 1.0
    ground_truth = exact_ground_truth(dataset, top_k=workload.top_k, filtered=filtered)

    with tempfile.TemporaryDirectory(prefix=f"rune-bench-{workload.name}-") as temporary:
        root = Path(temporary)
        data_directory = root / "data"
        process = RuneProcess(
            binary=rune_binary,
            data_directory=data_directory,
            port=reserve_local_port(),
            startup_timeout_seconds=workload.startup_timeout_seconds,
        )
        try:
            initial_startup_ms, rune_version = process.start()
        except Exception:
            process.crash()
            raise
        sampler = RssSampler(process.pid, workload.memory_sample_interval_ms)
        sampler.start()

        try:
            with RuneClient(
                process.base_url,
                timeout=workload.request_timeout_seconds,
            ) as client:
                insertion = _build_collection(client, workload, dataset)
                _warm_up(client, workload, dataset, filtered)
                search = _run_searches(process.base_url, workload, dataset, ground_truth, filtered)
                status = client.status()
                client.flush()

            peak_rss, steady_rss = sampler.stop()
            disk_bytes = allocated_directory_bytes(data_directory)
            resources = ResourceMetrics(
                peak_rss_bytes=peak_rss,
                steady_rss_bytes=steady_rss,
                disk_bytes=disk_bytes,
                bytes_per_vector=disk_bytes / workload.dataset.record_count,
                record_cache=RecordCacheMetrics.model_validate(status.record_cache.model_dump()),
            )

            process.crash()
            recovery_ms, recovery_version = process.start()
            if recovery_version != rune_version:
                raise RuntimeError("Rune version changed during recovery")
            with RuneClient(
                process.base_url,
                timeout=workload.request_timeout_seconds,
            ) as client:
                recovered_status = client.status()
                if recovered_status.active_records != workload.dataset.record_count:
                    raise RuntimeError("recovery returned the wrong active record count")
                if recovered_status.previous_shutdown_clean:
                    raise RuntimeError("unclean recovery was reported as a clean shutdown")
                verification = client.search(
                    collection="benchmark",
                    vector=dataset.queries[0],
                    top_k=workload.top_k,
                    filter=_query_filter(filtered),
                    ef_search=_ef_search(workload),
                )
                if not verification.results:
                    raise RuntimeError("recovered collection returned no search results")

            process.stop()
        except Exception:
            sampler.stop()
            process.crash()
            raise

    return WorkloadOutput(
        rune_version=rune_version,
        result=BenchmarkRunResult(
            workload=workload,
            dataset=dataset.manifest,
            insertion=insertion,
            search=search,
            resources=resources,
            recovery=RecoveryMetrics(
                initial_startup_ms=initial_startup_ms,
                unclean_recovery_ms=recovery_ms,
                recovered_records=recovered_status.active_records,
                previous_shutdown_clean=recovered_status.previous_shutdown_clean,
            ),
        ),
    )


def write_artifact(path: Path, artifact: BenchmarkArtifact) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(
        artifact.model_dump_json(indent=2) + "\n",
        encoding="utf-8",
    )
    temporary.replace(path)


def _build_collection(
    client: RuneClient,
    workload: WorkloadConfig,
    dataset: Dataset,
) -> InsertionMetrics:
    build_started = time.perf_counter()
    client.create_collection(
        name="benchmark",
        dimensions=workload.dataset.dimensions,
        distance_metric=workload.dataset.metric.value,
        index_type=workload.index_type,
        m=workload.hnsw.m,
        ef_construction=workload.hnsw.ef_construction,
        ef_search=workload.hnsw.ef_search,
        seed=workload.hnsw.seed,
    )

    insertion_started = time.perf_counter()
    for start in range(0, workload.dataset.record_count, workload.batch_size):
        stop = min(start + workload.batch_size, workload.dataset.record_count)
        records = [
            RecordInput(
                id=_record_id(index),
                vector=dataset.vectors[index].tolist(),
                metadata={
                    "benchmark_partition": ("selected" if dataset.eligible[index] else "other")
                },
            )
            for index in range(start, stop)
        ]
        client.insert_many(collection="benchmark", records=records)
    insertion_seconds = time.perf_counter() - insertion_started
    client.flush()
    build_seconds = time.perf_counter() - build_started

    return InsertionMetrics(
        records=workload.dataset.record_count,
        client_batches=math.ceil(workload.dataset.record_count / workload.batch_size),
        wall_seconds=insertion_seconds,
        records_per_second=workload.dataset.record_count / insertion_seconds,
        build_and_flush_seconds=build_seconds,
    )


def _warm_up(
    client: RuneClient,
    workload: WorkloadConfig,
    dataset: Dataset,
    filtered: bool,
) -> None:
    for index in range(workload.warmup_queries):
        client.search(
            collection="benchmark",
            vector=dataset.queries[index % workload.dataset.query_count],
            top_k=workload.top_k,
            filter=_query_filter(filtered),
            ef_search=_ef_search(workload),
        )


def _run_searches(
    base_url: str,
    workload: WorkloadConfig,
    dataset: Dataset,
    ground_truth: IntMatrix,
    filtered: bool,
) -> SearchMetrics:
    query_groups = [
        list(range(worker, workload.dataset.query_count, workload.workers))
        for worker in range(workload.workers)
    ]
    started = time.perf_counter()
    with ThreadPoolExecutor(max_workers=workload.workers) as executor:
        futures = [
            executor.submit(
                _search_worker,
                base_url,
                workload,
                dataset,
                query_indexes,
                filtered,
            )
            for query_indexes in query_groups
        ]
        samples = [sample for future in futures for sample in future.result()]
    wall_seconds = time.perf_counter() - started
    samples.sort(key=lambda sample: sample.query_index)

    actual = [sample.result_ids for sample in samples]
    expected = [row.tolist() for row in ground_truth]
    successful = [sample for sample in samples if sample.error is None]
    failures = [sample.error for sample in samples if sample.error is not None]

    return SearchMetrics(
        successful_queries=len(successful),
        failed_queries=len(failures),
        failure_messages=[message for message in failures if message is not None][:20],
        wall_seconds=wall_seconds,
        queries_per_second=len(successful) / wall_seconds,
        recall_at_k=recall_at_k(expected, actual),
        client_latency=latency_summary(
            sample.client_latency_ms
            for sample in successful
            if sample.client_latency_ms is not None
        ),
        rune_latency=latency_summary(
            sample.rune_latency_ms for sample in successful if sample.rune_latency_ms is not None
        ),
    )


def _search_worker(
    base_url: str,
    workload: WorkloadConfig,
    dataset: Dataset,
    query_indexes: list[int],
    filtered: bool,
) -> list[QuerySample]:
    samples: list[QuerySample] = []
    with RuneClient(base_url, timeout=workload.request_timeout_seconds) as client:
        for query_index in query_indexes:
            started = time.perf_counter()
            try:
                response = client.search(
                    collection="benchmark",
                    vector=dataset.queries[query_index],
                    top_k=workload.top_k,
                    filter=_query_filter(filtered),
                    ef_search=_ef_search(workload),
                )
                client_latency_ms = (time.perf_counter() - started) * 1000.0
                samples.append(
                    QuerySample(
                        query_index=query_index,
                        result_ids=[_record_index(result.id) for result in response.results],
                        client_latency_ms=client_latency_ms,
                        rune_latency_ms=response.search_time_ms,
                        error=None,
                    )
                )
            except RuneError as error:
                samples.append(
                    QuerySample(
                        query_index=query_index,
                        result_ids=[],
                        client_latency_ms=None,
                        rune_latency_ms=None,
                        error=f"{type(error).__name__}: {error}",
                    )
                )
    return samples


def _query_filter(filtered: bool) -> Filter | None:
    return Filter.eq("benchmark_partition", "selected") if filtered else None


def _ef_search(workload: WorkloadConfig) -> int | None:
    return workload.hnsw.ef_search if workload.index_type == "hnsw" else None


def _record_id(index: int) -> str:
    return f"record-{index:08d}"


def _record_index(record_id: str) -> int:
    prefix = "record-"
    if not record_id.startswith(prefix):
        raise ValueError(f"unexpected benchmark record ID: {record_id}")
    return int(record_id.removeprefix(prefix))
