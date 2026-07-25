# Rune

Rune is a lightweight, persistent vector database written in C++20. It stores
fixed-dimension embeddings with metadata and supports exact or custom HNSW
similarity search using cosine, squared-Euclidean, and dot-product distance.
Rune implements its own search indexes and binary persistence rather than
wrapping another vector database.

## Tech stack

| Area | Technology |
| --- | --- |
| Core | C++20 and the standard library |
| Build system | CMake |
| HTTP API | cpp-httplib |
| JSON | nlohmann/json |
| Python SDK | Python 3.11+, httpx, Pydantic, and NumPy |
| Testing | GoogleTest |
| Storage | Fixed-size pages, a bounded clock buffer pool, redo WAL, and atomic compaction |
| Vector search | Exact scan and custom HNSW |
| Runtime checks | AddressSanitizer, UndefinedBehaviorSanitizer, and ThreadSanitizer |
| Continuous integration | GitHub Actions on macOS and Ubuntu |

## Python SDK

Rune includes a typed synchronous Python client:

```console
python -m pip install -e ./clients/python
```

```python
import numpy as np

from rune_client import RuneClient

with RuneClient("http://127.0.0.1:8080") as client:
    results = client.search(
        collection="papers",
        vector=np.array([1.0, 0.0, 0.0], dtype=np.float32),
        top_k=10,
        include_metadata=True,
    )
```

See [the Python client documentation](clients/python/README.md) for collection
management, batch insertion, metadata filters, exceptions, and testing.
