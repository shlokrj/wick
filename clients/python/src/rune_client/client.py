from __future__ import annotations

from collections.abc import Iterable, Mapping
from typing import Any, Literal, TypeVar
from urllib.parse import quote

import httpx
from pydantic import BaseModel, TypeAdapter
from pydantic import ValidationError as PydanticValidationError

from rune_client._validation import (
    MAX_BATCH_RECORDS,
    MAX_HTTP_BATCH_RECORDS,
    VectorLike,
    normalize_metadata,
    normalize_vector,
    validate_collection_name,
    validate_ef_search,
    validate_external_id,
    validate_top_k,
)
from rune_client.exceptions import (
    BatchInsertError,
    CollectionAlreadyExistsError,
    CollectionNotFoundError,
    DuplicateIdError,
    RecordNotFoundError,
    RuneAPIError,
    RuneConflictError,
    RuneConnectionError,
    RuneError,
    RuneInputError,
    RuneNotFoundError,
    RuneProtocolError,
    RuneServerError,
    RuneTimeoutError,
    RuneValidationError,
)
from rune_client.filters import Filter
from rune_client.models import (
    Collection,
    CollectionCreate,
    DistanceMetric,
    ExactIndexConfig,
    FlushResult,
    Health,
    HnswIndexConfig,
    InsertResult,
    Record,
    RecordInput,
    SearchResponse,
    ServerStatus,
)

ModelT = TypeVar("ModelT", bound=BaseModel)

_ERROR_TYPES: dict[str, type[RuneAPIError]] = {
    "COLLECTION_NOT_FOUND": CollectionNotFoundError,
    "RECORD_NOT_FOUND": RecordNotFoundError,
    "COLLECTION_ALREADY_EXISTS": CollectionAlreadyExistsError,
    "DUPLICATE_ID": DuplicateIdError,
}


class RuneClient:
    """Synchronous typed client for Rune's versioned HTTP API."""

    def __init__(
        self,
        base_url: str,
        *,
        timeout: float | httpx.Timeout = 5.0,
        transport: httpx.BaseTransport | None = None,
    ) -> None:
        try:
            parsed_url = httpx.URL(base_url)
        except (TypeError, ValueError) as error:
            raise RuneInputError("base_url must be a valid HTTP or HTTPS URL") from error
        if parsed_url.scheme not in {"http", "https"} or parsed_url.host is None:
            raise RuneInputError("base_url must be an absolute HTTP or HTTPS URL")

        self._http = httpx.Client(
            base_url=base_url.rstrip("/") + "/",
            timeout=timeout,
            transport=transport,
        )

    def __enter__(self) -> RuneClient:
        return self

    def __exit__(self, *_: object) -> None:
        self.close()

    def close(self) -> None:
        self._http.close()

    @property
    def is_closed(self) -> bool:
        return self._http.is_closed

    def health(self) -> Health:
        response = self._request("GET", "v1/health", expected_status=200)
        return self._parse_model(response, Health)

    def status(self) -> ServerStatus:
        response = self._request("GET", "v1/status", expected_status=200)
        return self._parse_model(response, ServerStatus)

    def flush(self) -> FlushResult:
        response = self._request("POST", "v1/flush", expected_status=200)
        return self._parse_model(response, FlushResult)

    def create_collection(
        self,
        *,
        name: str,
        dimensions: int,
        distance_metric: DistanceMetric | str,
        index_type: Literal["exact", "hnsw"] = "exact",
        m: int = 16,
        ef_construction: int = 200,
        ef_search: int = 64,
        seed: int = 42,
    ) -> Collection:
        try:
            metric = DistanceMetric(distance_metric)
            index: ExactIndexConfig | HnswIndexConfig
            if index_type == "exact":
                index = ExactIndexConfig()
            elif index_type == "hnsw":
                index = HnswIndexConfig(
                    m=m,
                    ef_construction=ef_construction,
                    ef_search=ef_search,
                    seed=seed,
                )
            else:
                raise ValueError("index_type must be 'exact' or 'hnsw'")
            request = CollectionCreate(
                name=name,
                dimensions=dimensions,
                distance_metric=metric,
                index=index,
            )
        except (PydanticValidationError, ValueError) as error:
            raise RuneInputError(str(error)) from error

        response = self._request(
            "POST",
            "v1/collections",
            expected_status=201,
            json=request.model_dump(mode="json"),
        )
        return self._parse_model(response, Collection, envelope="collection")

    def list_collections(self) -> list[Collection]:
        response = self._request("GET", "v1/collections", expected_status=200)
        payload = self._json_payload(response)
        if not isinstance(payload, dict) or "collections" not in payload:
            raise RuneProtocolError("Rune response is missing the 'collections' envelope")
        try:
            return TypeAdapter(list[Collection]).validate_python(payload["collections"])
        except PydanticValidationError as error:
            raise RuneProtocolError("Rune returned an invalid collection-list response") from error

    def get_collection(self, name: str) -> Collection:
        path = f"v1/collections/{self._collection_path(name)}"
        response = self._request("GET", path, expected_status=200)
        return self._parse_model(response, Collection, envelope="collection")

    def delete_collection(self, name: str) -> None:
        path = f"v1/collections/{self._collection_path(name)}"
        self._request("DELETE", path, expected_status=204)

    def insert(
        self,
        *,
        collection: str,
        record_id: str,
        vector: VectorLike,
        metadata: Mapping[str, object] | None = None,
    ) -> InsertResult:
        try:
            record = RecordInput.model_validate(
                {
                    "id": record_id,
                    "vector": normalize_vector(vector),
                    "metadata": normalize_metadata({} if metadata is None else metadata),
                }
            )
        except (PydanticValidationError, ValueError) as error:
            raise RuneInputError(str(error)) from error
        return self._insert_record(collection, record)

    def insert_many(
        self,
        *,
        collection: str,
        records: Iterable[RecordInput],
    ) -> list[InsertResult]:
        self._collection_path(collection)
        materialized = list(records)
        if len(materialized) > MAX_BATCH_RECORDS:
            raise RuneInputError(f"a batch must not exceed {MAX_BATCH_RECORDS} records")
        if any(not isinstance(record, RecordInput) for record in materialized):
            raise RuneInputError("records must contain only RecordInput values")
        record_ids = [record.id for record in materialized]
        if len(record_ids) != len(set(record_ids)):
            raise RuneInputError("record IDs must be unique within a batch")

        inserted: list[InsertResult] = []
        for record in materialized:
            try:
                inserted.append(self._insert_record(collection, record))
            except RuneError as error:
                raise BatchInsertError(inserted, error) from error
        return inserted

    def insert_batch(
        self,
        *,
        collection: str,
        records: Iterable[RecordInput],
    ) -> list[InsertResult]:
        collection_path = self._collection_path(collection)
        materialized = list(records)
        if not materialized:
            return []
        if len(materialized) > MAX_HTTP_BATCH_RECORDS:
            raise RuneInputError(
                f"a bulk HTTP batch must not exceed {MAX_HTTP_BATCH_RECORDS} records"
            )
        if any(not isinstance(record, RecordInput) for record in materialized):
            raise RuneInputError("records must contain only RecordInput values")
        record_ids = [record.id for record in materialized]
        if len(record_ids) != len(set(record_ids)):
            raise RuneInputError("record IDs must be unique within a batch")

        path = f"v1/collections/{collection_path}/records/batch"
        response = self._request(
            "POST",
            path,
            expected_status=201,
            json={"records": [record.model_dump(mode="json") for record in materialized]},
        )
        payload = self._json_payload(response)
        if not isinstance(payload, dict) or "records" not in payload:
            raise RuneProtocolError("Rune response is missing the 'records' envelope")
        try:
            return TypeAdapter(list[InsertResult]).validate_python(payload["records"])
        except PydanticValidationError as error:
            raise RuneProtocolError("Rune returned an invalid batch-insert response") from error

    def get_record(self, collection: str, record_id: str) -> Record:
        path = self._record_path(collection, record_id)
        response = self._request("GET", path, expected_status=200)
        return self._parse_model(response, Record, envelope="record")

    def delete_record(self, collection: str, record_id: str) -> None:
        path = self._record_path(collection, record_id)
        self._request("DELETE", path, expected_status=204)

    def search(
        self,
        *,
        collection: str,
        vector: VectorLike,
        top_k: int,
        filter: Filter | None = None,  # noqa: A002
        include_vector: bool = False,
        include_metadata: bool = False,
        ef_search: int | None = None,
    ) -> SearchResponse:
        try:
            query = normalize_vector(vector)
            limit = validate_top_k(top_k)
            if filter is not None and not isinstance(filter, Filter):
                raise ValueError("filter must be a rune_client.Filter")
            if not isinstance(include_vector, bool) or not isinstance(include_metadata, bool):
                raise ValueError("include_vector and include_metadata must be booleans")
            breadth = validate_ef_search(ef_search) if ef_search is not None else None
        except ValueError as error:
            raise RuneInputError(str(error)) from error

        payload: dict[str, Any] = {
            "vector": query,
            "top_k": limit,
            "include_vector": include_vector,
            "include_metadata": include_metadata,
        }
        if filter is not None:
            payload["filter"] = filter.to_dict()
        if breadth is not None:
            payload["ef_search"] = breadth

        path = f"v1/collections/{self._collection_path(collection)}/search"
        response = self._request("POST", path, expected_status=200, json=payload)
        return self._parse_model(response, SearchResponse)

    def _insert_record(self, collection: str, record: RecordInput) -> InsertResult:
        path = f"v1/collections/{self._collection_path(collection)}/records"
        response = self._request(
            "POST",
            path,
            expected_status=201,
            json=record.model_dump(mode="json"),
        )
        return self._parse_model(response, InsertResult)

    def _record_path(self, collection: str, record_id: str) -> str:
        collection_path = self._collection_path(collection)
        try:
            normalized_id = validate_external_id(record_id)
        except ValueError as error:
            raise RuneInputError(str(error)) from error
        return f"v1/collections/{collection_path}/records/{quote(normalized_id, safe='')}"

    @staticmethod
    def _collection_path(collection: str) -> str:
        try:
            normalized_name = validate_collection_name(collection)
        except ValueError as error:
            raise RuneInputError(str(error)) from error
        return quote(normalized_name, safe="")

    def _request(
        self,
        method: str,
        path: str,
        *,
        expected_status: int,
        json: object | None = None,
    ) -> httpx.Response:
        try:
            response = self._http.request(method, path, json=json)
        except httpx.TimeoutException as error:
            raise RuneTimeoutError(f"{method} {path} timed out") from error
        except httpx.RequestError as error:
            raise RuneConnectionError(f"{method} {path} failed: {error}") from error

        if response.status_code == expected_status:
            return response
        if 200 <= response.status_code < 300:
            raise RuneProtocolError(
                f"Rune returned HTTP {response.status_code}; expected {expected_status}"
            )
        raise self._api_error(response)

    def _api_error(self, response: httpx.Response) -> RuneAPIError:
        payload = self._json_payload(response)
        if not isinstance(payload, dict):
            raise RuneProtocolError("Rune error response must be a JSON object")
        error = payload.get("error")
        if not isinstance(error, dict):
            raise RuneProtocolError("Rune error response is missing the 'error' envelope")
        code = error.get("code")
        message = error.get("message")
        if not isinstance(code, str) or not isinstance(message, str):
            raise RuneProtocolError("Rune error response must contain string code and message")

        error_type = _ERROR_TYPES.get(code)
        if error_type is None:
            if response.status_code == 404:
                error_type = RuneNotFoundError
            elif response.status_code == 409:
                error_type = RuneConflictError
            elif response.status_code in {400, 413, 422}:
                error_type = RuneValidationError
            elif response.status_code >= 500:
                error_type = RuneServerError
            else:
                error_type = RuneAPIError
        return error_type(response.status_code, code, message)

    @staticmethod
    def _json_payload(response: httpx.Response) -> object:
        try:
            return response.json()
        except ValueError as error:
            raise RuneProtocolError(
                f"Rune returned non-JSON content with HTTP {response.status_code}"
            ) from error

    def _parse_model(
        self,
        response: httpx.Response,
        model: type[ModelT],
        *,
        envelope: str | None = None,
    ) -> ModelT:
        payload = self._json_payload(response)
        if envelope is not None:
            if not isinstance(payload, dict) or envelope not in payload:
                raise RuneProtocolError(f"Rune response is missing the '{envelope}' envelope")
            payload = payload[envelope]
        try:
            return model.model_validate(payload)
        except PydanticValidationError as error:
            raise RuneProtocolError(
                f"Rune returned an invalid {model.__name__} response"
            ) from error
