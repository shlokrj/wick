from __future__ import annotations

import hashlib
from dataclasses import dataclass

import numpy as np
import numpy.typing as npt

from rune_bench.schema import DatasetConfig, DatasetManifest, DistanceMetric

FloatMatrix = npt.NDArray[np.float32]
BoolVector = npt.NDArray[np.bool_]
IntMatrix = npt.NDArray[np.int64]


@dataclass(frozen=True, slots=True)
class Dataset:
    vectors: FloatMatrix
    queries: FloatMatrix
    eligible: BoolVector
    manifest: DatasetManifest


def generate_dataset(config: DatasetConfig) -> Dataset:
    generator = np.random.default_rng(config.seed)
    vectors = generator.standard_normal(
        (config.record_count, config.dimensions),
        dtype=np.float32,
    )
    queries = generator.standard_normal(
        (config.query_count, config.dimensions),
        dtype=np.float32,
    )

    if config.metric is DistanceMetric.COSINE:
        vectors = _normalize_rows(vectors)
        queries = _normalize_rows(queries)

    eligible_count = max(1, round(config.record_count * config.metadata_selectivity))
    eligible = np.zeros(config.record_count, dtype=np.bool_)
    eligible[generator.permutation(config.record_count)[:eligible_count]] = True

    digest = hashlib.sha256()
    digest.update(vectors.tobytes(order="C"))
    digest.update(queries.tobytes(order="C"))
    digest.update(eligible.tobytes(order="C"))

    return Dataset(
        vectors=np.ascontiguousarray(vectors, dtype=np.float32),
        queries=np.ascontiguousarray(queries, dtype=np.float32),
        eligible=eligible,
        manifest=DatasetManifest(
            sha256=digest.hexdigest(),
            record_count=config.record_count,
            query_count=config.query_count,
            dimensions=config.dimensions,
            seed=config.seed,
            metric=config.metric,
            metadata_selectivity=config.metadata_selectivity,
            eligible_records=eligible_count,
        ),
    )


def exact_ground_truth(
    dataset: Dataset,
    *,
    top_k: int,
    filtered: bool,
) -> IntMatrix:
    candidate_ids = (
        np.flatnonzero(dataset.eligible)
        if filtered
        else np.arange(dataset.vectors.shape[0], dtype=np.int64)
    )
    if top_k > candidate_ids.size:
        raise ValueError("top_k exceeds the eligible dataset")

    candidates = dataset.vectors[candidate_ids]
    neighbors = np.empty((dataset.queries.shape[0], top_k), dtype=np.int64)
    for query_index, query in enumerate(dataset.queries):
        distances = _distances(candidates, query, dataset.manifest.metric)
        selected = np.argpartition(distances, top_k - 1)[:top_k]
        ordered = selected[np.lexsort((candidate_ids[selected], distances[selected]))]
        neighbors[query_index] = candidate_ids[ordered]
    return neighbors


def _normalize_rows(values: FloatMatrix) -> FloatMatrix:
    norms = np.linalg.norm(values, axis=1, keepdims=True)
    if np.any(norms == 0.0):
        raise ValueError("generated dataset contains an unexpected zero vector")
    return np.asarray(values / norms, dtype=np.float32)


def _distances(
    vectors: FloatMatrix,
    query: npt.NDArray[np.float32],
    metric: DistanceMetric,
) -> npt.NDArray[np.float32]:
    if metric is DistanceMetric.COSINE:
        return np.asarray(1.0 - vectors @ query, dtype=np.float32)
    if metric is DistanceMetric.DOT_PRODUCT:
        return np.asarray(-(vectors @ query), dtype=np.float32)
    differences = vectors - query
    return np.asarray(np.einsum("ij,ij->i", differences, differences), dtype=np.float32)
