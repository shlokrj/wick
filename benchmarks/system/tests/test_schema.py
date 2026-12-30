from __future__ import annotations

from pathlib import Path

import pytest
from pydantic import ValidationError

from wick_bench.schema import (
    BenchmarkProfile,
    DatasetConfig,
    DistanceMetric,
    HnswConfig,
    WorkloadConfig,
)


def _workload(**overrides: object) -> WorkloadConfig:
    values: dict[str, object] = {
        "name": "smoke-cosine",
        "dataset": DatasetConfig(
            record_count=128,
            query_count=20,
            dimensions=32,
            seed=42,
            metric=DistanceMetric.COSINE,
            metadata_selectivity=0.5,
        ),
        "top_k": 5,
        "hnsw": HnswConfig(m=8, ef_construction=64, ef_search=32),
    }
    values.update(overrides)
    return WorkloadConfig.model_validate(values)


def test_profile_schema_is_versioned_and_forbids_unknown_fields() -> None:
    profile = BenchmarkProfile(
        schema_version="1",
        name="smoke",
        workloads=[_workload()],
    )
    assert BenchmarkProfile.model_validate_json(profile.model_dump_json()) == profile

    with pytest.raises(ValidationError):
        BenchmarkProfile.model_validate(
            {
                "schema_version": "2",
                "name": "smoke",
                "workloads": [_workload().model_dump()],
            }
        )


def test_workload_rejects_impossible_filter_and_worker_shapes() -> None:
    with pytest.raises(ValidationError, match="top_k"):
        _workload(top_k=100)
    with pytest.raises(ValidationError, match="workers"):
        _workload(workers=21)


def test_repository_profiles_match_the_versioned_schema() -> None:
    profiles = Path(__file__).parents[1] / "profiles"
    loaded = [
        BenchmarkProfile.model_validate_json(path.read_text(encoding="utf-8"))
        for path in sorted(profiles.glob("*.json"))
    ]
    assert [profile.name for profile in loaded] == ["full", "local", "smoke"]
    assert {workload.index_type for profile in loaded for workload in profile.workloads} == {
        "exact",
        "hnsw",
    }
