# wick Python client

`wick-client` is the typed synchronous Python client for wick's `/v1` HTTP
API. It supports Python 3.11+, validates requests before network I/O, accepts
NumPy vectors, and parses responses into Pydantic models.

## Install

From a wick checkout:

```console
python -m pip install -e ./clients/python
```

The client is not published to PyPI yet.

## Use

Start wick:

```console
cmake --preset release
cmake --build --preset release
./build/release/wick serve --data-dir ./wick-data --host 127.0.0.1 --port 8080
```

Then use the SDK:

```python
import numpy as np

from wick_client import Filter, RecordInput, WickClient

with WickClient("http://127.0.0.1:8080", timeout=5.0) as client:
    client.create_collection(
        name="papers",
        dimensions=3,
        distance_metric="euclidean",
        index_type="hnsw",
        m=8,
        ef_construction=64,
        ef_search=32,
    )

    client.insert_many(
        collection="papers",
        records=[
            RecordInput(
                id="paper-001",
                vector=[1.0, 0.0, 0.0],
                metadata={"field": "biology", "year": 2026},
            ),
            RecordInput(
                id="paper-002",
                vector=[0.0, 1.0, 0.0],
                metadata={"field": "physics", "year": 2025},
            ),
        ],
    )

    response = client.search(
        collection="papers",
        vector=np.array([1.0, 0.0, 0.0], dtype=np.float32),
        top_k=5,
        filter=Filter.all_of(
            Filter.eq("field", "biology"),
            Filter.gte("year", 2024),
        ),
        include_metadata=True,
    )

    for result in response.results:
        print(result.id, result.distance, result.metadata)
```

`WickClient` also provides:

- `health()`, `status()`, and `flush()`;
- `list_collections()`, `get_collection()`, and `delete_collection()`;
- `insert()`, `get_record()`, and `delete_record()`;
- exact and HNSW search options, including `ef_search`.

Every path component is percent-encoded separately. IDs containing spaces and
other ordinary URL-reserved characters work. The SDK rejects `/` in record
IDs because wick's current HTTP router decodes an encoded slash before route
matching, making that record impossible to retrieve or delete through the
REST API.

## Filters

`Filter` supports every wick operator:

```python
Filter.eq("field", "biology")
Filter.neq("status", "withdrawn")
Filter.gt("year", 2020)
Filter.gte("year", 2024)
Filter.lt("citations", 100)
Filter.lte("score", 0.9)
Filter.in_("source", ["journal", "conference"])
Filter.not_in("status", ["draft"])
Filter.contains("abstract", "fish")
Filter.exists("doi")
Filter.all_of(...)
Filter.any_of(...)
Filter.not_(...)
```

Field names, operands, nesting depth, and node count are validated locally.

## Batch semantics

`insert_many()` validates and materializes the entire batch before sending the
first request, then sends one insertion at a time over its reused HTTP
connection. This preserves precise partial-progress reporting for general
application code.

If a server or transport failure occurs, `BatchInsertError.inserted` contains
the successful insertions and `BatchInsertError.cause` contains the underlying
error. Those earlier records remain committed. A local validation failure
sends no requests. Batches are limited to 1,000 records.

`insert_batch()` sends the validated records to wick in one bounded HTTP
request. It is intended for controlled bulk loading and returns results in
input order. The server validates the whole request shape and duplicate IDs
before insertion. A conflict with data already stored in the collection can
still leave the successful prefix committed, so the endpoint is not
transactional.
Bulk HTTP batches are limited to 256 records and the server caps the complete
request body at 8 MiB.

## Errors

All SDK exceptions derive from `WickError`.

- `WickInputError`: local validation failed.
- `WickTimeoutError` and `WickConnectionError`: no response was received.
- `CollectionNotFoundError` and `RecordNotFoundError`: missing resources.
- `CollectionAlreadyExistsError` and `DuplicateIdError`: conflicts.
- `WickValidationError`: wick rejected the request.
- `WickServerError`: wick reported an internal or storage error.
- `WickProtocolError`: the response did not match the documented API.

API exceptions retain `status_code`, wick's `code`, and its `message`.

The client does not currently retry requests. Callers must decide whether a
failed mutation is safe to retry.

## Develop and test

```console
python -m pip install -e './clients/python[dev]'
ruff format --check clients/python
ruff check clients/python
cd clients/python && mypy src tests examples
pytest -m 'not integration'
```

Run the live-server integration test separately:

```console
WICK_TEST_URL=http://127.0.0.1:8080 \
  pytest clients/python/tests/test_integration.py -v
```

The runnable example is
[`examples/basic.py`](examples/basic.py).
