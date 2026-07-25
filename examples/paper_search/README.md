# Rune paper search

This example turns a natural-language research question into a normalized text
embedding, searches it against Rune's cosine HNSW index, and displays ranked
papers with metadata filters and latency. The included 18-paper corpus is
original synthetic demo data, not a copy of published abstracts.

Rune is the database and retrieval engine in this stack. The Python service
only generates embeddings, while the Next.js server route translates a browser
request into one embedding request and one Rune search request.

```text
browser -> Next.js /api/search -> embedding service
                              -> Rune /v1/collections/papers/search

papers.json -> ingestion command -> embedding service
                                -> Rune Python SDK -> Rune
```

## Quick start with Docker

From this directory:

```console
docker compose up --build
```

The first start downloads the Sentence Transformer model into the
`model-cache` volume, builds Rune, and loads the corpus. Open
[http://127.0.0.1:3000](http://127.0.0.1:3000) when the frontend reports
healthy.

Compose also exposes Rune on port 8080 and the embedding service on port 8000.
The `rune-data` volume preserves Rune's database. Ingestion uses `--reset`, so
each Compose start replaces only the demo's `papers` collection.

Stop the stack with:

```console
docker compose down
```

Add `--volumes` only when you also want to remove the local Rune data and model
cache.

## Native local setup

The native launcher expects CMake, a C++20 compiler, Node.js 20 or newer,
Python 3.11–3.13, and curl. Python 3.12 is the recommended local runtime because
PyTorch wheel availability can lag behind new Python releases.

From the repository root, build Rune:

```console
cmake --preset release
cmake --build --preset release --parallel
```

Create the demo environment and install the real embedding model:

```console
cd examples/paper_search
python3.12 -m venv .venv
.venv/bin/python -m pip install -e ../../clients/python -e '.[model,dev]'
```

Install the UI dependencies:

```console
cd frontend
npm install
cd ..
```

Then start Rune, the embedding service, ingestion, and Next.js together:

```console
./run_demo.sh
```

Open [http://127.0.0.1:3000](http://127.0.0.1:3000). The launcher owns its
child processes and stops them when it exits. Rune and embedding-service logs
are written beneath the ignored `.demo-data` directory.

To use a different Rune binary or Python environment:

```console
RUNE_BIN=/path/to/rune PYTHON_BIN=/path/to/python ./run_demo.sh
```

## Try the retrieval

The initial question is:

> How does animal orientation affect image-based weight estimation?

The leading matches should discuss fish pose, biomass, morphometrics, and
orientation correction. Filter the same question to `Aquaculture vision`,
2024, or `Rune demo proceedings` to see Rune metadata predicates applied
before the final ranking.

Every result shows cosine similarity, title, abstract, authors, field, source,
and year. The left rail separates model latency, Rune's own reported search
time, and end-to-end request time.

## Components

| Component | Responsibility | Port |
| --- | --- | --- |
| Rune | Persistent vectors, metadata, HNSW indexing, filters, and ranking | 8080 |
| FastAPI | Query/document embeddings with `all-MiniLM-L6-v2` | 8000 |
| Ingestion | Corpus validation and batched insertion through `rune-client` | One shot |
| Next.js | Search orchestration and browser interface | 3000 |

The embedding API exposes:

| Method | Path | Purpose |
| --- | --- | --- |
| `GET` | `/health` | Model, readiness, and dimensions |
| `POST` | `/embed` | One query or document vector |
| `POST` | `/embed/batch` | Up to 64 document or query vectors |

Text is capped at 8,192 characters. The UI route accepts queries between 2 and
1,000 characters, returns at most 20 results, and restricts filters to values
present in the bundled corpus.

## Development checks

Python:

```console
.venv/bin/ruff format --check embedding_service ingestion tests
.venv/bin/ruff check embedding_service ingestion tests
.venv/bin/mypy embedding_service ingestion
.venv/bin/pytest
```

Frontend:

```console
cd frontend
npm run lint
npm test
npm run build
npm audit --omit=dev
```

Python tests inject a deterministic encoder and do not download the model.
The native demo is the end-to-end check that uses the real Sentence
Transformer.

## Troubleshooting

- If a health check never becomes ready, inspect `.demo-data/rune.log` and
  `.demo-data/embeddings.log`.
- If a port is occupied, stop the existing process on 3000, 8000, or 8080
  before running the convenience launcher.
- If ingestion reports an incompatible existing collection, rerun it with
  `--reset`; this deletes only `papers`.
- The first embedding startup is slower because it downloads and initializes
  the model. Later runs reuse the local cache.
- The corpus is intentionally small. It demonstrates integration and
  relevance, not benchmark-quality retrieval evaluation.
