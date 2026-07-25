from __future__ import annotations

import os
import uuid

import numpy as np
import pytest

from rune_client import Filter, RecordInput, RecordNotFoundError, RuneClient


@pytest.mark.integration
def test_primary_workflow_against_running_rune() -> None:
    base_url = os.getenv("RUNE_TEST_URL")
    if base_url is None:
        pytest.skip("RUNE_TEST_URL is not set")

    collection = f"python-{uuid.uuid4().hex[:12]}"
    with RuneClient(base_url) as client:
        assert client.health().status == "ok"
        client.create_collection(
            name=collection,
            dimensions=3,
            distance_metric="euclidean",
            index_type="hnsw",
            m=8,
            ef_construction=64,
            ef_search=32,
            seed=2026,
        )
        try:
            inserted = client.insert_many(
                collection=collection,
                records=[
                    RecordInput(
                        id="fish pose",
                        vector=[1.0, 0.0, 0.0],
                        metadata={"field": "biology", "year": 2026},
                    ),
                    RecordInput(
                        id="old-biology",
                        vector=[0.9, 0.1, 0.0],
                        metadata={"field": "biology", "year": 2020},
                    ),
                    RecordInput(
                        id="physics",
                        vector=[0.0, 1.0, 0.0],
                        metadata={"field": "physics", "year": 2026},
                    ),
                ],
            )
            assert len(inserted) == 3
            assert client.get_record(collection, "fish pose").internal_id == 0

            results = client.search(
                collection=collection,
                vector=np.array([1.0, 0.0, 0.0], dtype=np.float32),
                top_k=3,
                filter=Filter.all_of(
                    Filter.eq("field", "biology"),
                    Filter.gte("year", 2024),
                ),
                include_metadata=True,
                ef_search=32,
            )
            assert [result.id for result in results.results] == ["fish pose"]
            assert results.results[0].metadata == {
                "field": "biology",
                "year": 2026,
            }

            client.delete_record(collection, "fish pose")
            with pytest.raises(RecordNotFoundError):
                client.get_record(collection, "fish pose")
        finally:
            client.delete_collection(collection)
