from __future__ import annotations

import argparse
import json
import math
from collections.abc import Sequence
from contextlib import suppress
from pathlib import Path

import httpx
from pydantic import BaseModel, ConfigDict, Field, TypeAdapter, ValidationError
from rune_client import (
    CollectionAlreadyExistsError,
    CollectionNotFoundError,
    DistanceMetric,
    RecordInput,
    RuneClient,
)

COLLECTION_NAME = "papers"
DEFAULT_CORPUS = Path(__file__).resolve().parent.parent / "data" / "papers.json"
MAX_EMBEDDING_BATCH = 64
MetadataScalar = bool | int | float | str | None
MetadataValue = MetadataScalar | list[MetadataScalar]


class DemoModel(BaseModel):
    model_config = ConfigDict(extra="forbid", frozen=True, strict=True)


class Paper(DemoModel):
    id: str = Field(min_length=1, max_length=128, pattern=r"^[A-Za-z0-9][A-Za-z0-9._-]*$")
    title: str = Field(min_length=1, max_length=300)
    abstract: str = Field(min_length=1, max_length=8_000)
    authors: list[str] = Field(min_length=1, max_length=20)
    year: int = Field(ge=1900, le=2100)
    field: str = Field(min_length=1, max_length=100)
    source: str = Field(min_length=1, max_length=200)

    @property
    def embedding_text(self) -> str:
        return f"Title: {self.title}\nAbstract: {self.abstract}"

    def metadata(self) -> dict[str, MetadataValue]:
        authors: list[MetadataScalar] = list(self.authors)
        return {
            "title": self.title,
            "abstract": self.abstract,
            "authors": authors,
            "year": self.year,
            "field": self.field,
            "source": self.source,
        }


class BatchEmbeddingResponse(DemoModel):
    embeddings: list[list[float]]
    model: str
    dimensions: int = Field(ge=1)


class IngestionResult(DemoModel):
    collection: str
    records: int
    dimensions: int
    model: str


def load_corpus(path: Path) -> list[Paper]:
    try:
        payload = json.loads(path.read_text(encoding="utf-8"))
        papers = TypeAdapter(list[Paper]).validate_python(payload)
    except OSError as error:
        raise ValueError(f"could not read corpus at {path}: {error}") from error
    except (json.JSONDecodeError, ValidationError) as error:
        raise ValueError(f"invalid corpus at {path}: {error}") from error

    if not papers:
        raise ValueError("the corpus must contain at least one paper")
    ids = [paper.id for paper in papers]
    if len(ids) != len(set(ids)):
        raise ValueError("paper IDs must be unique")
    return papers


def embed_documents(
    client: httpx.Client,
    papers: Sequence[Paper],
    *,
    batch_size: int = 32,
) -> tuple[list[list[float]], str, int]:
    if not 1 <= batch_size <= MAX_EMBEDDING_BATCH:
        raise ValueError(f"batch_size must be between 1 and {MAX_EMBEDDING_BATCH}")

    embeddings: list[list[float]] = []
    model: str | None = None
    dimensions: int | None = None

    for offset in range(0, len(papers), batch_size):
        batch = papers[offset : offset + batch_size]
        response = client.post(
            "/embed/batch",
            json={
                "texts": [paper.embedding_text for paper in batch],
                "input_type": "document",
            },
        )
        response.raise_for_status()
        try:
            result = BatchEmbeddingResponse.model_validate(response.json())
        except (ValueError, ValidationError) as error:
            raise ValueError("the embedding service returned an invalid response") from error

        if len(result.embeddings) != len(batch):
            raise ValueError("the embedding service returned the wrong number of vectors")
        if dimensions is not None and result.dimensions != dimensions:
            raise ValueError("the embedding dimension changed during ingestion")
        if model is not None and result.model != model:
            raise ValueError("the embedding model changed during ingestion")

        for vector in result.embeddings:
            is_finite = all(math.isfinite(value) for value in vector)
            if len(vector) != result.dimensions or not is_finite:
                raise ValueError("the embedding service returned an invalid vector")

        dimensions = result.dimensions
        model = result.model
        embeddings.extend(result.embeddings)

    if dimensions is None or model is None:
        raise ValueError("cannot embed an empty corpus")
    return embeddings, model, dimensions


def prepare_collection(client: RuneClient, dimensions: int, *, reset: bool) -> None:
    if reset:
        with suppress(CollectionNotFoundError):
            client.delete_collection(COLLECTION_NAME)

    try:
        client.create_collection(
            name=COLLECTION_NAME,
            dimensions=dimensions,
            distance_metric=DistanceMetric.COSINE,
            index_type="hnsw",
            m=16,
            ef_construction=200,
            ef_search=64,
        )
    except CollectionAlreadyExistsError:
        existing = client.get_collection(COLLECTION_NAME)
        if existing.dimensions != dimensions:
            raise ValueError(
                f"existing {COLLECTION_NAME!r} collection has {existing.dimensions} dimensions; "
                f"expected {dimensions}. Rerun with --reset."
            ) from None
        if existing.distance_metric is not DistanceMetric.COSINE:
            raise ValueError(
                f"existing {COLLECTION_NAME!r} collection does not use cosine distance. "
                "Rerun with --reset."
            ) from None


def ingest_corpus(
    rune: RuneClient,
    embedding_client: httpx.Client,
    papers: Sequence[Paper],
    *,
    reset: bool,
    batch_size: int = 32,
) -> IngestionResult:
    vectors, model, dimensions = embed_documents(
        embedding_client,
        papers,
        batch_size=batch_size,
    )
    prepare_collection(rune, dimensions, reset=reset)
    records = [
        RecordInput(id=paper.id, vector=vector, metadata=paper.metadata())
        for paper, vector in zip(papers, vectors, strict=True)
    ]
    rune.insert_many(collection=COLLECTION_NAME, records=records)
    rune.flush()
    return IngestionResult(
        collection=COLLECTION_NAME,
        records=len(records),
        dimensions=dimensions,
        model=model,
    )


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Load the demo paper corpus into Rune.")
    parser.add_argument("--rune-url", default="http://127.0.0.1:8080")
    parser.add_argument("--embedding-url", default="http://127.0.0.1:8000")
    parser.add_argument("--corpus", type=Path, default=DEFAULT_CORPUS)
    parser.add_argument("--batch-size", type=int, default=32)
    parser.add_argument(
        "--reset",
        action="store_true",
        help="delete and recreate only the demo's papers collection",
    )
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    papers = load_corpus(args.corpus)
    with (
        RuneClient(args.rune_url, timeout=30.0) as rune,
        httpx.Client(base_url=args.embedding_url, timeout=120.0) as embedding_client,
    ):
        result = ingest_corpus(
            rune,
            embedding_client,
            papers,
            reset=args.reset,
            batch_size=args.batch_size,
        )
    print(
        f"ingested {result.records} records into {result.collection!r} "
        f"({result.dimensions} dimensions, {result.model})"
    )


if __name__ == "__main__":
    main()
