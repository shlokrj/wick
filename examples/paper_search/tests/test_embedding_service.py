from __future__ import annotations

from collections.abc import Sequence

from fastapi.testclient import TestClient

from embedding_service.app import MAX_BATCH_SIZE, MAX_TEXT_LENGTH, create_app
from embedding_service.encoder import InputType


class FakeEncoder:
    def __init__(self) -> None:
        self.calls: list[tuple[list[str], InputType]] = []

    @property
    def model_name(self) -> str:
        return "test/three-dimensional"

    @property
    def dimensions(self) -> int:
        return 3

    def encode(self, texts: Sequence[str], input_type: InputType) -> list[list[float]]:
        values = list(texts)
        self.calls.append((values, input_type))
        return [[float(len(text)), 0.5, -0.5] for text in values]


def test_health_reports_the_active_encoder() -> None:
    with TestClient(create_app(FakeEncoder())) as client:
        response = client.get("/health")

    assert response.status_code == 200
    assert response.json() == {
        "status": "ok",
        "model": "test/three-dimensional",
        "dimensions": 3,
    }


def test_embed_trims_text_and_uses_query_mode() -> None:
    encoder = FakeEncoder()
    with TestClient(create_app(encoder)) as client:
        response = client.post("/embed", json={"text": "  fish posture  "})

    assert response.status_code == 200
    assert response.json() == {
        "embedding": [12.0, 0.5, -0.5],
        "model": "test/three-dimensional",
        "dimensions": 3,
    }
    assert encoder.calls == [(["fish posture"], "query")]


def test_batch_embed_defaults_to_document_mode() -> None:
    encoder = FakeEncoder()
    with TestClient(create_app(encoder)) as client:
        response = client.post("/embed/batch", json={"texts": ["first", "second"]})

    assert response.status_code == 200
    assert response.json()["embeddings"] == [[5.0, 0.5, -0.5], [6.0, 0.5, -0.5]]
    assert encoder.calls == [(["first", "second"], "document")]


def test_embedding_requests_are_bounded_and_strict() -> None:
    with TestClient(create_app(FakeEncoder())) as client:
        blank = client.post("/embed", json={"text": "   "})
        long_text = client.post("/embed", json={"text": "x" * (MAX_TEXT_LENGTH + 1)})
        empty_batch = client.post("/embed/batch", json={"texts": []})
        large_batch = client.post(
            "/embed/batch",
            json={"texts": ["paper"] * (MAX_BATCH_SIZE + 1)},
        )
        extra = client.post("/embed", json={"text": "paper", "unknown": True})

    assert blank.status_code == 422
    assert long_text.status_code == 422
    assert empty_batch.status_code == 422
    assert large_batch.status_code == 422
    assert extra.status_code == 422
