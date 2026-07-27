from __future__ import annotations

import json
from pathlib import Path

import httpx
import pytest
from rune_client import RuneClient

from ingestion.ingest import (
    COLLECTION_NAME,
    Paper,
    embed_documents,
    ingest_corpus,
    load_corpus,
)


def paper(record_id: str = "paper-one") -> Paper:
    return Paper(
        id=record_id,
        title="Fish posture and size",
        abstract="Body orientation changes image-based morphometric estimates.",
        authors=["Test Author"],
        year=2024,
        field="Aquaculture vision",
        source="Rune demo proceedings",
    )


def test_loads_the_demo_corpus() -> None:
    corpus = Path(__file__).resolve().parent.parent / "data" / "papers.json"

    papers = load_corpus(corpus)

    assert len(papers) == 18
    assert len({item.id for item in papers}) == 18
    assert papers[0].embedding_text.startswith("Title: ")


def test_rejects_duplicate_ids_before_ingestion(tmp_path: Path) -> None:
    payload = [paper().model_dump(mode="json"), paper().model_dump(mode="json")]
    corpus = tmp_path / "duplicate.json"
    corpus.write_text(json.dumps(payload), encoding="utf-8")

    with pytest.raises(ValueError, match="IDs must be unique"):
        load_corpus(corpus)


def test_rejects_invalid_embedding_responses() -> None:
    def handler(request: httpx.Request) -> httpx.Response:
        assert request.url.path == "/embed/batch"
        return httpx.Response(
            200,
            json={
                "embeddings": [[1.0, 0.0]],
                "model": "test/model",
                "dimensions": 2,
            },
        )

    with (
        httpx.Client(
            base_url="http://embeddings.test",
            transport=httpx.MockTransport(handler),
        ) as client,
        pytest.raises(ValueError, match="wrong number"),
    ):
        embed_documents(client, [paper("one"), paper("two")])


def test_resets_creates_and_populates_the_demo_collection() -> None:
    requests: list[tuple[str, str, object]] = []
    embedding_batches: list[int] = []
    internal_id = 0

    def embedding_handler(request: httpx.Request) -> httpx.Response:
        body = json.loads(request.content)
        assert body["input_type"] == "document"
        embedding_batches.append(len(body["texts"]))
        return httpx.Response(
            200,
            json={
                "embeddings": [[0.8, 0.6] for _ in body["texts"]],
                "model": "test/two-dimensional",
                "dimensions": 2,
            },
        )

    def rune_handler(request: httpx.Request) -> httpx.Response:
        nonlocal internal_id
        body = json.loads(request.content) if request.content else None
        requests.append((request.method, request.url.path, body))
        if request.method == "DELETE":
            return httpx.Response(
                404,
                json={
                    "error": {
                        "code": "COLLECTION_NOT_FOUND",
                        "message": "collection does not exist",
                    }
                },
            )
        if request.url.path == "/v1/collections":
            return httpx.Response(
                201,
                json={
                    "collection": {
                        "name": COLLECTION_NAME,
                        "dimensions": 2,
                        "distance_metric": "cosine",
                        "index": {
                            "type": "hnsw",
                            "m": 8,
                            "ef_construction": 32,
                            "ef_search": 64,
                            "seed": 42,
                        },
                        "active_records": 0,
                        "allocated_records": 0,
                        "tombstone_records": 0,
                        "tombstone_ratio": 0.0,
                        "index_recovery": "fresh",
                    }
                },
            )
        if request.url.path.endswith("/records/batch"):
            results = []
            for record in body["records"]:
                internal_id += 1
                results.append({"id": record["id"], "internal_id": internal_id})
            return httpx.Response(201, json={"records": results})
        if request.url.path == "/v1/flush":
            return httpx.Response(200, json={"flushed": True})
        raise AssertionError(f"unexpected Rune request: {request.method} {request.url.path}")

    papers = [paper("one"), paper("two")]
    with (
        httpx.Client(
            base_url="http://embeddings.test",
            transport=httpx.MockTransport(embedding_handler),
        ) as embedding_client,
        RuneClient(
            "http://rune.test",
            transport=httpx.MockTransport(rune_handler),
        ) as rune,
    ):
        result = ingest_corpus(rune, embedding_client, papers, reset=True, batch_size=1)

    assert result.records == 2
    assert result.dimensions == 2
    assert result.model == "test/two-dimensional"
    assert embedding_batches == [1, 1]
    assert requests[0][:2] == ("DELETE", "/v1/collections/papers")
    collection_request = requests[1][2]
    assert isinstance(collection_request, dict)
    assert collection_request["distance_metric"] == "cosine"
    assert collection_request["index"]["type"] == "hnsw"
    inserted = [
        record["id"]
        for _, path, body in requests
        if path.endswith("/records/batch") and isinstance(body, dict)
        for record in body["records"]
    ]
    assert inserted == ["one", "two"]
    assert requests[-1][:2] == ("POST", "/v1/flush")


def test_resumes_after_a_verified_corpus_prefix() -> None:
    inserted_ids: list[str] = []
    embedded_titles: list[str] = []
    papers = [paper("one"), paper("two"), paper("three")]

    collection = {
        "name": COLLECTION_NAME,
        "dimensions": 2,
        "distance_metric": "cosine",
        "index": {
            "type": "hnsw",
            "m": 8,
            "ef_construction": 32,
            "ef_search": 64,
            "seed": 42,
        },
        "active_records": 2,
        "allocated_records": 2,
        "tombstone_records": 0,
        "tombstone_ratio": 0.0,
        "index_recovery": "loaded",
    }

    def embedding_handler(request: httpx.Request) -> httpx.Response:
        body = json.loads(request.content)
        embedded_titles.extend(body["texts"])
        return httpx.Response(
            200,
            json={
                "embeddings": [[0.8, 0.6] for _ in body["texts"]],
                "model": "test/two-dimensional",
                "dimensions": 2,
            },
        )

    def rune_handler(request: httpx.Request) -> httpx.Response:
        if request.method == "GET" and request.url.path == "/v1/collections/papers":
            return httpx.Response(200, json={"collection": collection})
        if request.method == "GET" and "/records/" in request.url.path:
            record_id = request.url.path.rsplit("/", 1)[-1]
            internal_id = {"one": 0, "two": 1}[record_id]
            return httpx.Response(
                200,
                json={
                    "record": {
                        "id": record_id,
                        "internal_id": internal_id,
                        "vector": [0.8, 0.6],
                        "metadata": {},
                        "created_at_unix_ms": 1,
                    }
                },
            )
        if request.method == "POST" and request.url.path == "/v1/collections":
            return httpx.Response(
                409,
                json={
                    "error": {
                        "code": "COLLECTION_ALREADY_EXISTS",
                        "message": "collection already exists",
                    }
                },
            )
        if request.url.path.endswith("/records/batch"):
            body = json.loads(request.content)
            inserted_ids.extend(record["id"] for record in body["records"])
            return httpx.Response(
                201,
                json={
                    "records": [
                        {"id": record["id"], "internal_id": index + 2}
                        for index, record in enumerate(body["records"])
                    ]
                },
            )
        if request.url.path == "/v1/flush":
            return httpx.Response(200, json={"flushed": True})
        raise AssertionError(f"unexpected Rune request: {request.method} {request.url.path}")

    with (
        httpx.Client(
            base_url="http://embeddings.test",
            transport=httpx.MockTransport(embedding_handler),
        ) as embedding_client,
        RuneClient(
            "http://rune.test",
            transport=httpx.MockTransport(rune_handler),
        ) as rune,
    ):
        result = ingest_corpus(
            rune,
            embedding_client,
            papers,
            reset=False,
            resume=True,
            batch_size=2,
        )

    assert result.records == 3
    assert inserted_ids == ["three"]
    assert len(embedded_titles) == 1
    assert "Fish posture and size" in embedded_titles[0]
