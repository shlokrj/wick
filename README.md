# Rune

Rune is a lightweight, persistent vector database written in C++20. It stores
fixed-dimension embeddings with metadata and supports exact or custom HNSW
similarity search using cosine, squared-Euclidean, and dot-product distance.
Rune implements its own search indexes and binary persistence rather than
wrapping another vector database.

## Tech stack

- C++20 and the standard library
- CMake
- cpp-httplib
- nlohmann/json
- GoogleTest
- Custom append-only binary storage, redo WAL, and HNSW index formats
- AddressSanitizer and UndefinedBehaviorSanitizer
- GitHub Actions on macOS and Ubuntu
