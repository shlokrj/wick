from __future__ import annotations

import argparse
import json
import math
from collections.abc import Callable, Sequence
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
MAX_EMBEDDING_BATCH = 256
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
    url: str | None = Field(default=None, max_length=500, pattern=r"^https://")

    @property
    def embedding_text(self) -> str:
        return f"Title: {self.title}\nAbstract: {self.abstract}"

    def metadata(self) -> dict[str, MetadataValue]:
        authors: list[MetadataScalar] = list(self.authors)
        metadata: dict[str, MetadataValue] = {
            "title": self.title,
            "abstract": self.abstract,
            "authors": authors,
            "year": self.year,
            "field": self.field,
            "source": self.source,
        }
        if self.url is not None:
            metadata["url"] = self.url
        return metadata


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
        result = embed_document_batch(
            client,
            batch,
            expected_model=model,
            expected_dimensions=dimensions,
        )
        dimensions = result.dimensions
        model = result.model
        embeddings.extend(result.embeddings)

    if dimensions is None or model is None:
        raise ValueError("cannot embed an empty corpus")
    return embeddings, model, dimensions


def embed_document_batch(
    client: httpx.Client,
    papers: Sequence[Paper],
    *,
    expected_model: str | None = None,
    expected_dimensions: int | None = None,
) -> BatchEmbeddingResponse:
    response = client.post(
        "/embed/batch",
        json={
            "texts": [paper.embedding_text for paper in papers],
            "input_type": "document",
        },
    )
    response.raise_for_status()
    try:
        result = BatchEmbeddingResponse.model_validate(response.json())
    except (ValueError, ValidationError) as error:
        raise ValueError("the embedding service returned an invalid response") from error

    if len(result.embeddings) != len(papers):
        raise ValueError("the embedding service returned the wrong number of vectors")
    if expected_dimensions is not None and result.dimensions != expected_dimensions:
        raise ValueError("the embedding dimension changed during ingestion")
    if expected_model is not None and result.model != expected_model:
        raise ValueError("the embedding model changed during ingestion")

    for vector in result.embeddings:
        is_finite = all(math.isfinite(value) for value in vector)
        if len(vector) != result.dimensions or not is_finite:
            raise ValueError("the embedding service returned an invalid vector")
    return result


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
            m=8,
            ef_construction=32,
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


def find_resume_offset(client: RuneClient, papers: Sequence[Paper]) -> int:
    try:
        existing = client.get_collection(COLLECTION_NAME)
    except CollectionNotFoundError:
        return 0

    if (
        existing.tombstone_records != 0
        or existing.active_records != existing.allocated_records
    ):
        raise ValueError("cannot resume a collection that contains deleted records")

    offset = existing.active_records
    if offset > len(papers):
        raise ValueError(
            f"cannot resume {offset} existing records from a {len(papers)}-record corpus"
        )
    if offset == 0:
        return 0

    checkpoints = [(0, papers[0]), (offset - 1, papers[offset - 1])]
    for internal_id, paper in checkpoints:
        record = client.get_record(COLLECTION_NAME, paper.id)
        if record.id != paper.id or record.internal_id != internal_id:
            raise ValueError(
                "existing records are not the expected corpus prefix. Rerun with --reset."
            )
    return offset


def ingest_corpus(
    rune: RuneClient,
    embedding_client: httpx.Client,
    papers: Sequence[Paper],
    *,
    reset: bool,
    resume: bool = False,
    batch_size: int = 32,
    on_progress: Callable[[int, int], None] | None = None,
) -> IngestionResult:
    if not papers:
        raise ValueError("cannot ingest an empty corpus")
    if not 1 <= batch_size <= MAX_EMBEDDING_BATCH:
        raise ValueError(f"batch_size must be between 1 and {MAX_EMBEDDING_BATCH}")
    if reset and resume:
        raise ValueError("reset and resume cannot be used together")

    model: str | None = None
    dimensions: int | None = None
    inserted = find_resume_offset(rune, papers) if resume else 0
    first_offset = inserted

    for offset in range(first_offset, len(papers), batch_size):
        batch = papers[offset : offset + batch_size]
        result = embed_document_batch(
            embedding_client,
            batch,
            expected_model=model,
            expected_dimensions=dimensions,
        )
        if dimensions is None:
            dimensions = result.dimensions
            model = result.model
            prepare_collection(rune, dimensions, reset=reset)

        records = [
            RecordInput(id=paper.id, vector=vector, metadata=paper.metadata())
            for paper, vector in zip(batch, result.embeddings, strict=True)
        ]
        rune.insert_batch(collection=COLLECTION_NAME, records=records)
        inserted += len(records)
        if on_progress is not None:
            on_progress(inserted, len(papers))

    if dimensions is None and inserted == len(papers):
        result = embed_document_batch(embedding_client, papers[-1:])
        dimensions = result.dimensions
        model = result.model
        prepare_collection(rune, dimensions, reset=False)
        if on_progress is not None:
            on_progress(inserted, len(papers))

    rune.flush()
    if dimensions is None or model is None:
        raise ValueError("cannot ingest an empty corpus")
    return IngestionResult(
        collection=COLLECTION_NAME,
        records=inserted,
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
    parser.add_argument(
        "--resume",
        action="store_true",
        help="continue an unchanged corpus after its last verified indexed record",
    )
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    papers = load_corpus(args.corpus)
    next_progress = 1_000

    def show_progress(ingested: int, total: int) -> None:
        nonlocal next_progress
        if ingested >= next_progress or ingested == total:
            print(f"ingested {ingested:,} / {total:,} records", flush=True)
            next_progress = ((ingested // 1_000) + 1) * 1_000

    with (
        RuneClient(args.rune_url, timeout=30.0) as rune,
        httpx.Client(base_url=args.embedding_url, timeout=120.0) as embedding_client,
    ):
        result = ingest_corpus(
            rune,
            embedding_client,
            papers,
            reset=args.reset,
            resume=args.resume,
            batch_size=args.batch_size,
            on_progress=show_progress,
        )
    print(
        f"ingested {result.records} records into {result.collection!r} "
        f"({result.dimensions} dimensions, {result.model})"
    )


if __name__ == "__main__":
    main()
