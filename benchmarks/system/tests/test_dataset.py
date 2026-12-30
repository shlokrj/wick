from __future__ import annotations

import numpy as np

from wick_bench.dataset import Dataset, exact_ground_truth, generate_dataset
from wick_bench.schema import DatasetConfig, DatasetManifest, DistanceMetric


def _config(seed: int = 7) -> DatasetConfig:
    return DatasetConfig(
        record_count=40,
        query_count=5,
        dimensions=8,
        seed=seed,
        metric=DistanceMetric.COSINE,
        metadata_selectivity=0.25,
    )


def test_generation_is_seeded_normalized_and_hashed() -> None:
    first = generate_dataset(_config())
    second = generate_dataset(_config())
    different = generate_dataset(_config(seed=8))

    np.testing.assert_array_equal(first.vectors, second.vectors)
    np.testing.assert_array_equal(first.queries, second.queries)
    np.testing.assert_array_equal(first.eligible, second.eligible)
    assert first.manifest.sha256 == second.manifest.sha256
    assert first.manifest.sha256 != different.manifest.sha256
    np.testing.assert_allclose(np.linalg.norm(first.vectors, axis=1), 1.0, atol=1e-6)
    np.testing.assert_allclose(np.linalg.norm(first.queries, axis=1), 1.0, atol=1e-6)
    assert np.count_nonzero(first.eligible) == 10


def test_exact_ground_truth_handles_metrics_filters_and_ties() -> None:
    vectors = np.array(
        [
            [1.0, 0.0],
            [1.0, 0.0],
            [0.0, 1.0],
            [-1.0, 0.0],
        ],
        dtype=np.float32,
    )
    queries = np.array([[1.0, 0.0]], dtype=np.float32)
    eligible = np.array([False, True, True, False])

    for metric in DistanceMetric:
        dataset = Dataset(
            vectors=vectors,
            queries=queries,
            eligible=eligible,
            manifest=DatasetManifest(
                sha256="0" * 64,
                record_count=4,
                query_count=1,
                dimensions=2,
                seed=1,
                metric=metric,
                metadata_selectivity=0.5,
                eligible_records=2,
            ),
        )
        np.testing.assert_array_equal(
            exact_ground_truth(dataset, top_k=2, filtered=False),
            np.array([[0, 1]], dtype=np.int64),
        )
        np.testing.assert_array_equal(
            exact_ground_truth(dataset, top_k=2, filtered=True),
            np.array([[1, 2]], dtype=np.int64),
        )
