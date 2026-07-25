from __future__ import annotations

import json
from collections.abc import Callable
from typing import Any

import httpx
import numpy as np
import pytest

from rune_client import (
    BatchInsertError,
    CollectionAlreadyExistsError,
    CollectionNotFoundError,
    DuplicateIdError,
    Filter,
    RecordInput,
    RecordNotFoundError,
    RuneAPIError,
    RuneClient,
    RuneConnectionError,
    RuneInputError,
    RuneProtocolError,
    RuneServerError,
    RuneTimeoutError,
    RuneValidationError,
)

_COLLECTION = {
    "name": "papers",
    "dimensions": 2,
    "distance_metric": "euclidean",
    "index": {
        "type": "hnsw",
        "m": 8,
        "ef_construction": 64,
        "ef_search": 32,
        "seed": 2026,
    },
    "active_records": 1,
    "allocated_records": 1,
    "tombstone_records": 0,
    "tombstone_ratio": 0.0,
    "index_recovery": "fresh",
}

_RECORD = {
    "id": "paper 001",
    "internal_id": 0,
    "vector": [1.0, 2.0],
    "metadata": {"field": "biology", "year": 2026},
    "created_at_unix_ms": 1_782_000_000_000,
}


def _request_json(request: httpx.Request) -> dict[str, Any]:
    value = json.loads(request.content)
    assert isinstance(value, dict)
    return value


def test_client_performs_all_primary_operations_with_exact_payloads() -> None:
    requests: list[httpx.Request] = []

    def handler(request: httpx.Request) -> httpx.Response:
        requests.append(request)
        path = request.url.path
        if request.method == "GET" and path == "/v1/health":
            return httpx.Response(200, json={"status": "ok", "version": "0.1.0-dev"})
        if request.method == "GET" and path == "/v1/status":
            return httpx.Response(
                200,
                json={
                    "status": "ready",
                    "collections": 1,
                    "active_records": 1,
                    "allocated_records": 1,
                    "tombstone_records": 0,
                    "persistent": True,
                    "previous_shutdown_clean": True,
                    "record_cache": {
                        "hits": 12,
                        "misses": 4,
                        "evictions": 1,
                        "dirty_flushes": 2,
                        "hit_rate": 0.75,
                    },
                },
            )
        if request.method == "POST" and path == "/v1/flush":
            return httpx.Response(200, json={"flushed": True})
        if request.method == "POST" and path == "/v1/collections":
            return httpx.Response(201, json={"collection": _COLLECTION})
        if request.method == "GET" and path == "/v1/collections":
            return httpx.Response(200, json={"collections": [_COLLECTION]})
        if request.method == "GET" and path == "/v1/collections/papers":
            return httpx.Response(200, json={"collection": _COLLECTION})
        if request.method == "DELETE" and path == "/v1/collections/papers":
            return httpx.Response(204)
        if request.method == "POST" and path == "/v1/collections/papers/records":
            body = _request_json(request)
            return httpx.Response(201, json={"id": body["id"], "internal_id": 0})
        if request.method == "GET" and path == "/v1/collections/papers/records/paper 001":
            return httpx.Response(200, json={"record": _RECORD})
        if request.method == "DELETE" and path == "/v1/collections/papers/records/paper 001":
            return httpx.Response(204)
        if request.method == "POST" and path == "/v1/collections/papers/search":
            return httpx.Response(
                200,
                json={
                    "results": [
                        {
                            "id": "paper 001",
                            "internal_id": 0,
                            "distance": 0.0,
                            "vector": [1.0, 2.0],
                            "metadata": {"field": "biology", "year": 2026},
                        }
                    ],
                    "search_time_ms": 0.125,
                },
            )
        raise AssertionError(f"unexpected request: {request.method} {path}")

    transport = httpx.MockTransport(handler)
    with RuneClient("http://rune.test", transport=transport) as client:
        assert client.health().version == "0.1.0-dev"
        status = client.status()
        assert status.persistent is True
        assert status.record_cache.hits == 12
        assert status.record_cache.hit_rate == 0.75
        assert client.flush().flushed is True
        created = client.create_collection(
            name="papers",
            dimensions=2,
            distance_metric="euclidean",
            index_type="hnsw",
            m=8,
            ef_construction=64,
            ef_search=32,
            seed=2026,
        )
        assert created.index.type == "hnsw"
        assert client.list_collections() == [created]
        assert client.get_collection("papers") == created
        inserted = client.insert(
            collection="papers",
            record_id="paper 001",
            vector=np.array([1.0, 2.0], dtype=np.float32),
            metadata={"field": "biology", "year": 2026},
        )
        assert inserted.internal_id == 0
        record = client.get_record("papers", "paper 001")
        assert record.metadata["year"] == 2026
        searched = client.search(
            collection="papers",
            vector=np.array([1.0, 2.0], dtype=np.float64),
            top_k=3,
            filter=Filter.gte("year", 2024),
            include_vector=True,
            include_metadata=True,
            ef_search=48,
        )
        assert searched.results[0].id == "paper 001"
        client.delete_record("papers", "paper 001")
        client.delete_collection("papers")
    assert client.is_closed

    create_body = _request_json(requests[3])
    assert create_body["index"] == {
        "type": "hnsw",
        "m": 8,
        "ef_construction": 64,
        "ef_search": 32,
        "seed": 2026,
    }
    insert_body = _request_json(requests[6])
    assert insert_body == {
        "id": "paper 001",
        "vector": [1.0, 2.0],
        "metadata": {"field": "biology", "year": 2026},
    }
    search_body = _request_json(requests[8])
    assert search_body["filter"] == {
        "field": "year",
        "operator": "gte",
        "value": 2024,
    }
    assert search_body["ef_search"] == 48
    assert requests[7].url.raw_path.endswith(b"paper%20001")


@pytest.mark.parametrize(
    ("status", "code", "error_type"),
    [
        (404, "COLLECTION_NOT_FOUND", CollectionNotFoundError),
        (404, "RECORD_NOT_FOUND", RecordNotFoundError),
        (409, "COLLECTION_ALREADY_EXISTS", CollectionAlreadyExistsError),
        (409, "DUPLICATE_ID", DuplicateIdError),
        (422, "DIMENSION_MISMATCH", RuneValidationError),
        (500, "STORAGE_ERROR", RuneServerError),
    ],
)
def test_client_maps_structured_server_errors(
    status: int,
    code: str,
    error_type: type[RuneAPIError],
) -> None:
    def handler(_: httpx.Request) -> httpx.Response:
        return httpx.Response(
            status,
            json={"error": {"code": code, "message": "request failed"}},
        )

    with (
        RuneClient(
            "http://rune.test",
            transport=httpx.MockTransport(handler),
        ) as client,
        pytest.raises(error_type) as captured,
    ):
        client.health()
    assert captured.value.code == code
    assert captured.value.status_code == status


@pytest.mark.parametrize(
    "handler",
    [
        lambda _: httpx.Response(200, text="not-json"),
        lambda _: httpx.Response(200, json={"status": "wrong", "version": 1}),
        lambda _: httpx.Response(201, json={"status": "ok", "version": "dev"}),
        lambda _: httpx.Response(500, text="not-json"),
        lambda _: httpx.Response(500, json={"message": "missing envelope"}),
    ],
)
def test_client_rejects_malformed_or_unexpected_responses(
    handler: Callable[[httpx.Request], httpx.Response],
) -> None:
    with (
        RuneClient(
            "http://rune.test",
            transport=httpx.MockTransport(handler),
        ) as client,
        pytest.raises(RuneProtocolError),
    ):
        client.health()


def test_client_maps_timeout_and_connection_errors() -> None:
    def timeout(request: httpx.Request) -> httpx.Response:
        raise httpx.ReadTimeout("slow", request=request)

    def connection(request: httpx.Request) -> httpx.Response:
        raise httpx.ConnectError("offline", request=request)

    with (
        RuneClient(
            "http://rune.test",
            transport=httpx.MockTransport(timeout),
        ) as client,
        pytest.raises(RuneTimeoutError),
    ):
        client.health()
    with (
        RuneClient(
            "http://rune.test",
            transport=httpx.MockTransport(connection),
        ) as client,
        pytest.raises(RuneConnectionError),
    ):
        client.health()


def test_invalid_inputs_fail_before_network_io() -> None:
    requests = 0

    def handler(_: httpx.Request) -> httpx.Response:
        nonlocal requests
        requests += 1
        return httpx.Response(500)

    with RuneClient(
        "http://rune.test",
        transport=httpx.MockTransport(handler),
    ) as client:
        with pytest.raises(RuneInputError):
            client.insert(
                collection="papers",
                record_id="bad\nid",
                vector=[1.0],
            )
        with pytest.raises(RuneInputError):
            client.insert(
                collection="papers",
                record_id="bad/id",
                vector=[1.0],
            )
        with pytest.raises(RuneInputError):
            client.insert(
                collection="papers",
                record_id="id",
                vector=np.ones((2, 2)),
            )
        with pytest.raises(RuneInputError):
            client.insert(
                collection="papers",
                record_id="id",
                vector=[1.0],
                metadata={"nested": {"invalid": True}},
            )
        with pytest.raises(RuneInputError):
            client.search(collection="papers", vector=[1.0], top_k=0)
        with pytest.raises(RuneInputError):
            client.get_collection("Uppercase")
    assert requests == 0


def test_batch_insert_reports_partial_progress_and_prevalidates_duplicates() -> None:
    inserted_ids: list[str] = []

    def handler(request: httpx.Request) -> httpx.Response:
        body = _request_json(request)
        record_id = body["id"]
        assert isinstance(record_id, str)
        if record_id == "duplicate":
            return httpx.Response(
                409,
                json={
                    "error": {
                        "code": "DUPLICATE_ID",
                        "message": "record already exists",
                    }
                },
            )
        inserted_ids.append(record_id)
        return httpx.Response(
            201,
            json={"id": record_id, "internal_id": len(inserted_ids) - 1},
        )

    records = [
        RecordInput(id="first", vector=[1.0, 0.0]),
        RecordInput(id="duplicate", vector=[0.0, 1.0]),
        RecordInput(id="never-sent", vector=[1.0, 1.0]),
    ]
    with RuneClient(
        "http://rune.test",
        transport=httpx.MockTransport(handler),
    ) as client:
        with pytest.raises(BatchInsertError) as captured:
            client.insert_many(collection="papers", records=records)
        assert [result.id for result in captured.value.inserted] == ["first"]
        assert isinstance(captured.value.cause, DuplicateIdError)
        assert inserted_ids == ["first"]

        with pytest.raises(RuneInputError, match="unique"):
            client.insert_many(
                collection="papers",
                records=[
                    RecordInput(id="same", vector=[1.0]),
                    RecordInput(id="same", vector=[2.0]),
                ],
            )
        assert inserted_ids == ["first"]


def test_bulk_insert_uses_one_bounded_request() -> None:
    requests: list[httpx.Request] = []

    def handler(request: httpx.Request) -> httpx.Response:
        requests.append(request)
        body = _request_json(request)
        records = body["records"]
        assert isinstance(records, list)
        return httpx.Response(
            201,
            json={
                "records": [
                    {"id": record["id"], "internal_id": index}
                    for index, record in enumerate(records)
                ]
            },
        )

    records = [
        RecordInput(id="first", vector=[1.0, 0.0]),
        RecordInput(id="second", vector=[0.0, 1.0]),
    ]
    with RuneClient(
        "http://rune.test",
        transport=httpx.MockTransport(handler),
    ) as client:
        inserted = client.insert_batch(collection="papers", records=records)
        assert [result.id for result in inserted] == ["first", "second"]
        assert client.insert_batch(collection="papers", records=[]) == []

    assert len(requests) == 1
    assert requests[0].url.path == "/v1/collections/papers/records/batch"
