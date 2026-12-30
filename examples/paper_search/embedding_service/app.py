from __future__ import annotations

import os
from collections.abc import AsyncIterator
from contextlib import asynccontextmanager
from typing import Annotated, Literal

from fastapi import Depends, FastAPI, Request
from pydantic import BaseModel, ConfigDict, Field, field_validator

from embedding_service.encoder import Encoder, InputType, SentenceTransformerEncoder

DEFAULT_MODEL = "sentence-transformers/all-MiniLM-L6-v2"
MAX_TEXT_LENGTH = 8_192
MAX_BATCH_SIZE = 256


class ApiModel(BaseModel):
    model_config = ConfigDict(extra="forbid")


class EmbedRequest(ApiModel):
    text: str = Field(min_length=1, max_length=MAX_TEXT_LENGTH)
    input_type: InputType = "query"

    @field_validator("text")
    @classmethod
    def require_text(cls, value: str) -> str:
        if not value.strip():
            raise ValueError("text must not be blank")
        return value.strip()


class BatchEmbedRequest(ApiModel):
    texts: list[str] = Field(min_length=1, max_length=MAX_BATCH_SIZE)
    input_type: InputType = "document"

    @field_validator("texts")
    @classmethod
    def require_texts(cls, values: list[str]) -> list[str]:
        normalized = [value.strip() for value in values]
        if any(not value for value in normalized):
            raise ValueError("texts must not contain blank values")
        if any(len(value) > MAX_TEXT_LENGTH for value in normalized):
            raise ValueError(f"each text must not exceed {MAX_TEXT_LENGTH} characters")
        return normalized


class EmbedResponse(ApiModel):
    embedding: list[float]
    model: str
    dimensions: int


class BatchEmbedResponse(ApiModel):
    embeddings: list[list[float]]
    model: str
    dimensions: int


class HealthResponse(ApiModel):
    status: Literal["ok"]
    model: str
    dimensions: int


def current_encoder(request: Request) -> Encoder:
    return request.app.state.encoder  # type: ignore[no-any-return]


EncoderDependency = Annotated[Encoder, Depends(current_encoder)]


def create_app(encoder: Encoder | None = None) -> FastAPI:
    @asynccontextmanager
    async def lifespan(application: FastAPI) -> AsyncIterator[None]:
        if encoder is None:
            model_name = os.environ.get("EMBEDDING_MODEL", DEFAULT_MODEL)
            application.state.encoder = SentenceTransformerEncoder(model_name)
        else:
            application.state.encoder = encoder
        yield

    application = FastAPI(
        title="wick paper-search embeddings",
        version="0.1.0",
        lifespan=lifespan,
    )

    @application.get("/health", response_model=HealthResponse)
    def health(active_encoder: EncoderDependency) -> HealthResponse:
        return HealthResponse(
            status="ok",
            model=active_encoder.model_name,
            dimensions=active_encoder.dimensions,
        )

    @application.post("/embed", response_model=EmbedResponse)
    def embed(payload: EmbedRequest, active_encoder: EncoderDependency) -> EmbedResponse:
        vector = active_encoder.encode([payload.text], payload.input_type)[0]
        return EmbedResponse(
            embedding=vector,
            model=active_encoder.model_name,
            dimensions=active_encoder.dimensions,
        )

    @application.post("/embed/batch", response_model=BatchEmbedResponse)
    def embed_batch(
        payload: BatchEmbedRequest,
        active_encoder: EncoderDependency,
    ) -> BatchEmbedResponse:
        vectors = active_encoder.encode(payload.texts, payload.input_type)
        return BatchEmbedResponse(
            embeddings=vectors,
            model=active_encoder.model_name,
            dimensions=active_encoder.dimensions,
        )

    return application


app = create_app()
