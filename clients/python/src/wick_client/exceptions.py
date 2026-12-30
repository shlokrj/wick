from __future__ import annotations

from collections.abc import Sequence

from wick_client.models import InsertResult


class WickError(Exception):
    """Base class for all errors raised by the wick client."""


class WickInputError(WickError, ValueError):
    """A client input failed local validation before network I/O."""


class WickTransportError(WickError):
    """The request failed before wick returned an HTTP response."""


class WickConnectionError(WickTransportError):
    """wick could not be reached."""


class WickTimeoutError(WickTransportError):
    """A wick request exceeded its configured timeout."""


class WickProtocolError(WickError):
    """wick returned a response that does not match the documented API."""


class WickAPIError(WickError):
    """wick returned a structured non-success response."""

    def __init__(self, status_code: int, code: str, message: str) -> None:
        super().__init__(f"{code} ({status_code}): {message}")
        self.status_code = status_code
        self.code = code
        self.message = message


class WickNotFoundError(WickAPIError):
    """A requested wick resource was not found."""


class CollectionNotFoundError(WickNotFoundError):
    """A requested collection was not found."""


class RecordNotFoundError(WickNotFoundError):
    """A requested record was not found."""


class WickConflictError(WickAPIError):
    """A request conflicts with existing wick state."""


class CollectionAlreadyExistsError(WickConflictError):
    """A collection already uses the requested name."""


class DuplicateIdError(WickConflictError):
    """A collection already reserves the requested record ID."""


class WickValidationError(WickAPIError):
    """wick rejected a syntactically valid request."""


class WickServerError(WickAPIError):
    """wick reported an internal or storage failure."""


class BatchInsertError(WickError):
    """A client-side batch stopped after one insertion failed."""

    def __init__(
        self,
        inserted: Sequence[InsertResult],
        cause: WickError,
    ) -> None:
        self.inserted = tuple(inserted)
        self.cause = cause
        super().__init__(
            f"batch insertion stopped after {len(self.inserted)} successful record(s): {cause}"
        )
