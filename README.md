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
| Testing | GoogleTest |
| Storage | Fixed-size pages, a bounded clock buffer pool, append-only records, and a redo WAL |
| Vector search | Exact scan and custom HNSW |
| Runtime checks | AddressSanitizer, UndefinedBehaviorSanitizer, and ThreadSanitizer |
| Continuous integration | GitHub Actions on macOS and Ubuntu |
