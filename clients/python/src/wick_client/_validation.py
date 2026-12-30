from __future__ import annotations

import math
import re
from collections.abc import Mapping, Sequence
from numbers import Real
from typing import TypeAlias

import numpy as np
import numpy.typing as npt

MAX_COLLECTION_NAME_BYTES = 64
MAX_EXTERNAL_ID_BYTES = 512
MAX_VECTOR_DIMENSIONS = 65_536
MAX_API_TOP_K = 1_000
MAX_BATCH_RECORDS = 1_000
MAX_HTTP_BATCH_RECORDS = 256
MAX_METADATA_FIELDS = 64
MAX_METADATA_KEY_BYTES = 128
MAX_METADATA_STRING_BYTES = 4 << 10
MAX_METADATA_ARRAY_ELEMENTS = 256
MAX_METADATA_BYTES = 64 << 10
MAX_FILTER_DEPTH = 8
MAX_FILTER_NODES = 64
MAX_HNSW_M = 64
MAX_HNSW_EF = 4_096

MetadataScalar: TypeAlias = bool | int | float | str | None
MetadataValue: TypeAlias = MetadataScalar | list[MetadataScalar]
Metadata: TypeAlias = dict[str, MetadataValue]
VectorLike: TypeAlias = Sequence[float] | npt.NDArray[np.generic]

_COLLECTION_NAME = re.compile(r"^[a-z0-9_-]+$")
_FLOAT32_MAX = float(np.finfo(np.float32).max)
_INT64_MIN = -(1 << 63)
_INT64_MAX = (1 << 63) - 1


def _utf8_size(value: str, label: str) -> int:
    try:
        return len(value.encode("utf-8"))
    except UnicodeEncodeError as error:
        raise ValueError(f"{label} must be valid UTF-8") from error


def _has_control_character(value: str) -> bool:
    return any(ord(character) < 0x20 or ord(character) == 0x7F for character in value)


def validate_collection_name(name: object) -> str:
    if not isinstance(name, str):
        raise ValueError("collection name must be a string")
    size = _utf8_size(name, "collection name")
    if size == 0 or size > MAX_COLLECTION_NAME_BYTES:
        raise ValueError(
            f"collection name must contain between 1 and {MAX_COLLECTION_NAME_BYTES} bytes"
        )
    if _COLLECTION_NAME.fullmatch(name) is None:
        raise ValueError(
            "collection name may contain only lowercase letters, numbers, underscores, and hyphens"
        )
    return name


def validate_external_id(record_id: object) -> str:
    if not isinstance(record_id, str):
        raise ValueError("record ID must be a string")
    size = _utf8_size(record_id, "record ID")
    if size == 0 or size > MAX_EXTERNAL_ID_BYTES:
        raise ValueError(f"record ID must contain between 1 and {MAX_EXTERNAL_ID_BYTES} bytes")
    if _has_control_character(record_id):
        raise ValueError("record ID must not contain control characters")
    if "/" in record_id:
        raise ValueError(
            "record ID must not contain '/' because the current wick HTTP route "
            "cannot address encoded slashes"
        )
    return record_id


def validate_dimensions(dimensions: object) -> int:
    if isinstance(dimensions, bool) or not isinstance(dimensions, int):
        raise ValueError("collection dimensions must be an integer")
    if dimensions < 1 or dimensions > MAX_VECTOR_DIMENSIONS:
        raise ValueError(f"collection dimensions must be between 1 and {MAX_VECTOR_DIMENSIONS}")
    return dimensions


def validate_top_k(top_k: object) -> int:
    if isinstance(top_k, bool) or not isinstance(top_k, int):
        raise ValueError("top_k must be an integer")
    if top_k < 1 or top_k > MAX_API_TOP_K:
        raise ValueError(f"top_k must be between 1 and {MAX_API_TOP_K}")
    return top_k


def validate_ef_search(ef_search: object) -> int:
    if isinstance(ef_search, bool) or not isinstance(ef_search, int):
        raise ValueError("ef_search must be an integer")
    if ef_search < 1 or ef_search > MAX_HNSW_EF:
        raise ValueError(f"ef_search must be between 1 and {MAX_HNSW_EF}")
    return ef_search


def normalize_vector(vector: object) -> list[float]:
    if isinstance(vector, np.ndarray):
        if vector.ndim != 1:
            raise ValueError("vector must be one-dimensional")
        values = vector.tolist()
    else:
        if isinstance(vector, (str, bytes, bytearray)) or not isinstance(vector, Sequence):
            raise ValueError("vector must be a one-dimensional numeric sequence")
        values = list(vector)

    if not values:
        raise ValueError("vector must not be empty")
    if len(values) > MAX_VECTOR_DIMENSIONS:
        raise ValueError(f"vector must not exceed {MAX_VECTOR_DIMENSIONS} dimensions")

    normalized: list[float] = []
    for index, value in enumerate(values):
        if isinstance(value, (bool, np.bool_)) or not isinstance(value, Real):
            raise ValueError(f"vector element at index {index} must be a number")
        number = float(value)
        if not math.isfinite(number) or abs(number) > _FLOAT32_MAX:
            raise ValueError(f"vector element at index {index} must be a finite float32 value")
        normalized.append(number)
    return normalized


def validate_metadata_field(field: object) -> str:
    if not isinstance(field, str):
        raise ValueError("metadata field names must be strings")
    size = _utf8_size(field, "metadata field name")
    if size == 0 or size > MAX_METADATA_KEY_BYTES:
        raise ValueError(
            f"metadata field names must contain between 1 and {MAX_METADATA_KEY_BYTES} bytes"
        )
    if _has_control_character(field):
        raise ValueError("metadata field names must not contain control characters")
    return field


def _normalize_scalar(value: object, field: str) -> MetadataScalar:
    if value is None or isinstance(value, bool):
        return value
    if isinstance(value, int):
        if value < _INT64_MIN or value > _INT64_MAX:
            raise ValueError(f"metadata integer in field '{field}' exceeds int64 range")
        return value
    if isinstance(value, float):
        if not math.isfinite(value):
            raise ValueError(f"metadata field '{field}' must contain only finite numbers")
        return value
    if isinstance(value, str):
        size = _utf8_size(value, f"metadata string in field '{field}'")
        if size > MAX_METADATA_STRING_BYTES:
            raise ValueError(
                f"metadata string in field '{field}' exceeds {MAX_METADATA_STRING_BYTES} bytes"
            )
        return value
    raise ValueError("metadata values must be primitive or arrays of primitives")


def normalize_metadata_value(value: object, field: str) -> MetadataValue:
    if isinstance(value, (list, tuple)):
        if len(value) > MAX_METADATA_ARRAY_ELEMENTS:
            raise ValueError(
                f"metadata array in field '{field}' exceeds {MAX_METADATA_ARRAY_ELEMENTS} elements"
            )
        return [_normalize_scalar(element, field) for element in value]
    return _normalize_scalar(value, field)


def _scalar_size(value: MetadataScalar) -> int:
    if isinstance(value, str):
        return 1 + len(value.encode("utf-8"))
    return 1 + 8


def _value_size(value: MetadataValue) -> int:
    if isinstance(value, list):
        return 4 + sum(_scalar_size(element) for element in value)
    return _scalar_size(value)


def normalize_metadata(metadata: object) -> Metadata:
    if not isinstance(metadata, Mapping):
        raise ValueError("metadata must be a mapping")
    if len(metadata) > MAX_METADATA_FIELDS:
        raise ValueError(f"metadata must not exceed {MAX_METADATA_FIELDS} fields")

    normalized: Metadata = {}
    logical_size = 4
    for raw_field, value in metadata.items():
        field = validate_metadata_field(raw_field)
        normalized_value = normalize_metadata_value(value, field)
        logical_size += 4 + len(field.encode("utf-8")) + _value_size(normalized_value)
        if logical_size > MAX_METADATA_BYTES:
            raise ValueError("metadata exceeds the maximum logical size")
        normalized[field] = normalized_value
    return normalized
