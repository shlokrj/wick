from __future__ import annotations

from collections.abc import Sequence

from rune_client.models import InsertResult


class RuneError(Exception):
    """Base class for all errors raised by the Rune client."""


class RuneInputError(RuneError, ValueError):
    """A client input failed local validation before network I/O."""


class RuneTransportError(RuneError):
    """The request failed before Rune returned an HTTP response."""


class RuneConnectionError(RuneTransportError):
    """Rune could not be reached."""


class RuneTimeoutError(RuneTransportError):
    """A Rune request exceeded its configured timeout."""


class RuneProtocolError(RuneError):
    """Rune returned a response that does not match the documented API."""


class RuneAPIError(RuneError):
    """Rune returned a structured non-success response."""

    def __init__(self, status_code: int, code: str, message: str) -> None:
        super().__init__(f"{code} ({status_code}): {message}")
        self.status_code = status_code
        self.code = code
        self.message = message


class RuneNotFoundError(RuneAPIError):
    """A requested Rune resource was not found."""


class CollectionNotFoundError(RuneNotFoundError):
    """A requested collection was not found."""


class RecordNotFoundError(RuneNotFoundError):
    """A requested record was not found."""


class RuneConflictError(RuneAPIError):
    """A request conflicts with existing Rune state."""


class CollectionAlreadyExistsError(RuneConflictError):
    """A collection already uses the requested name."""


class DuplicateIdError(RuneConflictError):
    """A collection already reserves the requested record ID."""


class RuneValidationError(RuneAPIError):
    """Rune rejected a syntactically valid request."""


class RuneServerError(RuneAPIError):
    """Rune reported an internal or storage failure."""


class BatchInsertError(RuneError):
    """A client-side batch stopped after one insertion failed."""

    def __init__(
        self,
        inserted: Sequence[InsertResult],
        cause: RuneError,
    ) -> None:
        self.inserted = tuple(inserted)
        self.cause = cause
        super().__init__(
            f"batch insertion stopped after {len(self.inserted)} successful record(s): {cause}"
        )
