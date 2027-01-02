# wick

wick is a lightweight vector database for fast similarity search, written in
C++20. It stores fixed-dimension embeddings with metadata and supports exact or
custom HNSW search using cosine, squared-Euclidean, and dot-product distance.
wick implements its own search indexes and binary persistence rather than
wrapping another vector database.

## Tech stack

| Area | Technology |
| --- | --- |
| Core | C++20 and the standard library |
| Build system | CMake |
| HTTP API | cpp-httplib |
| JSON | nlohmann/json |
| Python SDK | Python 3.11+, httpx, Pydantic, and NumPy |
| Demo frontend | Next.js 16, React 19, and TypeScript |
| Embeddings | FastAPI and Sentence Transformers |
| Public demo data | arXiv CC0 metadata |
| Benchmarking | Python, NumPy, psutil, and versioned JSON artifacts |
| Local stack | Native processes or Docker Compose |
| Testing | GoogleTest |
| Storage | Fixed-size pages, a bounded clock buffer pool, redo WAL, and atomic compaction |
| Vector search | Exact scan and custom HNSW |
| Runtime checks | AddressSanitizer, UndefinedBehaviorSanitizer, and ThreadSanitizer |
| Continuous integration | GitHub Actions on macOS and Ubuntu |

## Python SDK

wick includes a typed synchronous Python client:

```console
python -m pip install -e ./clients/python
```

```python
import numpy as np

from wick_client import WickClient

with WickClient("http://127.0.0.1:8080") as client:
    results = client.search(
        collection="papers",
        vector=np.array([1.0, 0.0, 0.0], dtype=np.float32),
        top_k=10,
        include_metadata=True,
    )
```

See [the Python client documentation](clients/python/README.md) for collection
management, batch insertion, metadata filters, exceptions, and testing.

## Paper-search demo

The first full wick application is a local semantic search experience with a
fast original fixture and an optional 100,000-paper public arXiv corpus. It
generates text embeddings, ingests them through the Python SDK, searches
wick's cosine HNSW index, and shows ranked results, metadata filters, and
latency in a Next.js interface.

See [the paper-search guide](examples/paper_search/README.md) for the one-command
Docker workflow and native setup.

## What's next

1. **Query planning for filters.** Index metadata, then choose between an exact
   scan and HNSW from how many records match. Today a narrow filter makes the
   graph search widen until it finds enough matches.
2. **Atomic batches.** An option to insert a whole batch or none of it, through
   failures and restarts.
3. **Faster distance calculations**, measured before and after with recall.

## Benchmarks

wick includes a process-level benchmark harness that runs exact and HNSW
collections through the public HTTP API. It generates seeded vectors, computes
independent exact neighbors, records recall and latency, samples memory and
disk use, and verifies unclean recovery.

See [the benchmark guide](benchmarks/system/README.md) for the smoke, local, and
full profiles and the reproducibility rules.
