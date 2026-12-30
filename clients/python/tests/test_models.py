from __future__ import annotations

import math

import numpy as np
import pytest
from pydantic import ValidationError

from wick_client import (
    CollectionCreate,
    DistanceMetric,
    HnswIndexConfig,
    RecordInput,
)


def test_collection_create_serializes_exact_and_hnsw_configuration() -> None:
    exact = CollectionCreate(
        name="papers",
        dimensions=384,
        distance_metric=DistanceMetric.COSINE,
    )
    hnsw = CollectionCreate(
        name="images",
        dimensions=512,
        distance_metric=DistanceMetric.EUCLIDEAN,
        index=HnswIndexConfig(m=8, ef_construction=64, ef_search=32, seed=2026),
    )

    assert exact.model_dump(mode="json") == {
        "name": "papers",
        "dimensions": 384,
        "distance_metric": "cosine",
        "index": {"type": "exact"},
    }
    assert hnsw.model_dump(mode="json")["index"] == {
        "type": "hnsw",
        "m": 8,
        "ef_construction": 64,
        "ef_search": 32,
        "seed": 2026,
    }


@pytest.mark.parametrize("name", ["", "Uppercase", "with space", "../papers"])
def test_collection_create_rejects_invalid_names(name: str) -> None:
    with pytest.raises(ValidationError):
        CollectionCreate(
            name=name,
            dimensions=3,
            distance_metric=DistanceMetric.COSINE,
        )


@pytest.mark.parametrize(
    ("field", "value"),
    [
        ("m", 1),
        ("m", 65),
        ("ef_construction", 7),
        ("ef_search", 0),
        ("seed", -1),
        ("m", True),
    ],
)
def test_hnsw_configuration_rejects_invalid_parameters(field: str, value: object) -> None:
    values: dict[str, object] = {
        "m": 8,
        "ef_construction": 64,
        "ef_search": 32,
        "seed": 42,
    }
    values[field] = value

    with pytest.raises(ValidationError):
        HnswIndexConfig.model_validate(values)


def test_record_input_accepts_numpy_and_normalizes_metadata() -> None:
    record = RecordInput.model_validate(
        {
            "id": "paper 001",
            "vector": np.array([1.0, 2.5, -3.0], dtype=np.float32),
            "metadata": {
                "year": 2026,
                "score": 0.75,
                "reviewed": True,
                "source": "demo",
                "tags": ("vision", "biology"),
                "optional": None,
            },
        }
    )

    assert record.vector == [1.0, 2.5, -3.0]
    assert record.metadata["tags"] == ["vision", "biology"]


@pytest.mark.parametrize(
    "vector",
    [
        [],
        [True, 1.0],
        [math.nan],
        [math.inf],
        [[1.0, 2.0]],
        np.ones((2, 2), dtype=np.float32),
    ],
)
def test_record_input_rejects_invalid_vectors(vector: object) -> None:
    with pytest.raises(ValidationError):
        RecordInput.model_validate({"id": "record", "vector": vector})


@pytest.mark.parametrize(
    "metadata",
    [
        {"nested": {"value": 1}},
        {"number": math.nan},
        {"array": [["nested"]]},
        {"integer": 1 << 63},
        {"": "empty key"},
    ],
)
def test_record_input_rejects_invalid_metadata(metadata: object) -> None:
    with pytest.raises(ValidationError):
        RecordInput.model_validate({"id": "record", "vector": [1.0], "metadata": metadata})


def test_models_reject_unknown_fields() -> None:
    with pytest.raises(ValidationError):
        RecordInput.model_validate({"id": "record", "vector": [1.0], "unexpected": True})


def test_record_input_rejects_ids_that_cannot_be_addressed_by_http() -> None:
    with pytest.raises(ValidationError, match="encoded slashes"):
        RecordInput(id="paper/001", vector=[1.0])
