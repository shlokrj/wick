from __future__ import annotations

import math
from collections.abc import Sequence
from typing import Literal, Protocol

InputType = Literal["query", "document"]
MODEL_BATCH_SIZE = 128


class Encoder(Protocol):
    @property
    def model_name(self) -> str: ...

    @property
    def dimensions(self) -> int: ...

    def encode(self, texts: Sequence[str], input_type: InputType) -> list[list[float]]: ...


class SentenceTransformerEncoder:
    """Lazy runtime adapter around Sentence Transformers."""

    def __init__(self, model_name: str) -> None:
        import torch
        from sentence_transformers import SentenceTransformer

        self._torch = torch
        self._bulk_threads = torch.get_num_threads()
        self._model_name = model_name
        self._model = SentenceTransformer(model_name)
        dimensions = self._model.get_embedding_dimension()
        if dimensions is None or dimensions < 1:
            raise RuntimeError("the embedding model did not report a valid dimension")
        self._dimensions = int(dimensions)

    @property
    def model_name(self) -> str:
        return self._model_name

    @property
    def dimensions(self) -> int:
        return self._dimensions

    def encode(self, texts: Sequence[str], input_type: InputType) -> list[list[float]]:
        # One short question is faster on one thread. On a busy machine, many threads
        # wait on each other and turn milliseconds into seconds.
        self._torch.set_num_threads(1 if input_type == "query" else self._bulk_threads)
        encode_method = (
            self._model.encode_query if input_type == "query" else self._model.encode_document
        )
        encoded = encode_method(
            list(texts),
            batch_size=MODEL_BATCH_SIZE,
            normalize_embeddings=True,
            show_progress_bar=False,
        )
        vectors = encoded.tolist()
        if len(vectors) != len(texts):
            raise RuntimeError("the embedding model returned an unexpected number of vectors")

        normalized: list[list[float]] = []
        for vector in vectors:
            values = [float(value) for value in vector]
            if len(values) != self._dimensions or not all(math.isfinite(value) for value in values):
                raise RuntimeError("the embedding model returned an invalid vector")
            normalized.append(values)
        return normalized
