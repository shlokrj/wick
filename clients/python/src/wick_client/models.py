from __future__ import annotations

from enum import StrEnum
from typing import Annotated, Any, Literal, TypeAlias

from pydantic import BaseModel, ConfigDict, Field, field_validator, model_validator

from wick_client._validation import (
    MAX_HNSW_EF,
    MAX_HNSW_M,
    Metadata,
    normalize_metadata,
    normalize_vector,
    validate_collection_name,
    validate_dimensions,
    validate_external_id,
)


class DistanceMetric(StrEnum):
    COSINE = "cosine"
    EUCLIDEAN = "euclidean"
    DOT_PRODUCT = "dot_product"


class IndexRecovery(StrEnum):
    NOT_APPLICABLE = "not_applicable"
    FRESH = "fresh"
    LOADED = "loaded"
    REBUILT = "rebuilt"


class WickModel(BaseModel):
    model_config = ConfigDict(extra="forbid", frozen=True)


class ExactIndexConfig(WickModel):
    type: Literal["exact"] = "exact"


class HnswIndexConfig(WickModel):
    type: Literal["hnsw"] = "hnsw"
    m: int = 16
    ef_construction: int = 200
    ef_search: int = 64
    seed: int = 42

    @field_validator("m", "ef_construction", "ef_search", "seed", mode="before")
    @classmethod
    def require_integer(cls, value: Any) -> int:
        if isinstance(value, bool) or not isinstance(value, int):
            raise ValueError("HNSW parameters must be integers")
        return int(value)

    @model_validator(mode="after")
    def validate_parameters(self) -> HnswIndexConfig:
        if isinstance(self.m, bool) or self.m < 2 or self.m > MAX_HNSW_M:
            raise ValueError(f"HNSW m must be between 2 and {MAX_HNSW_M}")
        if (
            isinstance(self.ef_construction, bool)
            or self.ef_construction < self.m
            or self.ef_construction > MAX_HNSW_EF
        ):
            raise ValueError(f"HNSW ef_construction must be between m and {MAX_HNSW_EF}")
        if isinstance(self.ef_search, bool) or self.ef_search < 1 or self.ef_search > MAX_HNSW_EF:
            raise ValueError(f"HNSW ef_search must be between 1 and {MAX_HNSW_EF}")
        if isinstance(self.seed, bool) or self.seed < 0 or self.seed > (1 << 64) - 1:
            raise ValueError("HNSW seed must be an unsigned 64-bit integer")
        return self


IndexConfig: TypeAlias = Annotated[
    ExactIndexConfig | HnswIndexConfig,
    Field(discriminator="type"),
]


class CollectionCreate(WickModel):
    name: str
    dimensions: int
    distance_metric: DistanceMetric
    index: IndexConfig = Field(default_factory=ExactIndexConfig)

    @field_validator("name", mode="before")
    @classmethod
    def validate_name(cls, value: Any) -> str:
        return validate_collection_name(value)

    @field_validator("dimensions", mode="before")
    @classmethod
    def validate_dimension_count(cls, value: Any) -> int:
        return validate_dimensions(value)


class Collection(WickModel):
    name: str
    dimensions: int
    distance_metric: DistanceMetric
    index: IndexConfig
    active_records: int
    allocated_records: int
    tombstone_records: int
    tombstone_ratio: float
    index_recovery: IndexRecovery


class RecordInput(WickModel):
    id: str
    vector: list[float]
    metadata: Metadata = Field(default_factory=dict)

    @field_validator("id", mode="before")
    @classmethod
    def validate_id(cls, value: Any) -> str:
        return validate_external_id(value)

    @field_validator("vector", mode="before")
    @classmethod
    def validate_vector(cls, value: Any) -> list[float]:
        return normalize_vector(value)

    @field_validator("metadata", mode="before")
    @classmethod
    def validate_metadata(cls, value: Any) -> Metadata:
        return normalize_metadata(value)


class InsertResult(WickModel):
    id: str
    internal_id: int


class Record(WickModel):
    id: str
    internal_id: int
    vector: list[float]
    metadata: Metadata
    created_at_unix_ms: int


class SearchResult(WickModel):
    id: str
    internal_id: int
    distance: float
    vector: list[float] | None = None
    metadata: Metadata | None = None


class SearchResponse(WickModel):
    results: list[SearchResult]
    search_time_ms: float


class Health(WickModel):
    status: Literal["ok"]
    version: str


class RecordCacheStatus(WickModel):
    hits: int
    misses: int
    evictions: int
    dirty_flushes: int
    hit_rate: float


class ServerStatus(WickModel):
    status: Literal["ready"]
    collections: int
    active_records: int
    allocated_records: int
    tombstone_records: int
    persistent: bool
    previous_shutdown_clean: bool
    record_cache: RecordCacheStatus


class FlushResult(WickModel):
    flushed: Literal[True]
