# Rune paper search

This example turns a natural-language research question into a normalized text
embedding, searches it against Rune's cosine HNSW index, and displays ranked
papers with metadata filters and latency. It includes an original 18-paper
fixture for a fast first run and a reproducible path to 100,000 real public
arXiv paper records.

Rune is the database and retrieval engine in this stack. The Python service
only generates embeddings, while the Next.js server route translates a browser
request into one embedding request and one Rune search request.

```text
browser -> Next.js /api/search -> embedding service
                              -> Rune /v1/collections/papers/search

papers.json -> ingestion command -> embedding service
                                -> Rune Python SDK -> Rune

catalog.json ---------------------------> Next.js /api/status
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

## Use 100,000 public papers

arXiv publishes a weekly metadata snapshot through its official
[Kaggle dataset](https://www.kaggle.com/datasets/Cornell-University/arxiv).
The descriptive metadata is CC0 and includes titles, abstracts, authors,
identifiers, and classifications. Rune stores only that metadata and links
results back to the arXiv abstract page.

Install the Kaggle CLI in the demo environment and download the snapshot:

```console
.venv/bin/python -m pip install 'kaggle>=1.8,<2'
.venv/bin/kaggle datasets download \
  -d Cornell-University/arxiv \
  -f arxiv-metadata-oai-snapshot.json \
  -p .demo-data
```

Build a current 100,000-paper computer-science corpus and its UI catalog:

```console
.venv/bin/python -m ingestion.snapshot \
  .demo-data/arxiv-metadata-oai-snapshot.json \
  --limit 100000
```

Start the full local search:

```console
PAPER_CORPUS_PATH=.demo-data/arxiv-papers.json \
PAPER_CATALOG_PATH=.demo-data/arxiv-catalog.json \
./run_demo.sh
```

The first run embeds and indexes all records, and prints progress every 1,000
papers. If that first run is interrupted, resume the same ordered corpus after
the last verified record:

```console
PAPER_CORPUS_PATH=.demo-data/arxiv-papers.json \
PAPER_CATALOG_PATH=.demo-data/arxiv-catalog.json \
PAPER_RESUME=1 \
./run_demo.sh
```

Resume mode refuses collections with deleted records or a mismatched corpus
prefix. Later runs can reuse a complete persistent Rune collection:

```console
PAPER_CORPUS_PATH=.demo-data/arxiv-papers.json \
PAPER_CATALOG_PATH=.demo-data/arxiv-catalog.json \
PAPER_SKIP_INGEST=1 \
./run_demo.sh
```

For a smaller fresh subset, the API harvester uses arXiv's public Atom API,
keeps one connection, and enforces the required three-second request interval:

```console
.venv/bin/python -m ingestion.arxiv --limit 5000
```

The full snapshot is the recommended bulk path. See the official
[arXiv API terms](https://info.arxiv.org/help/api/tou.html) for metadata reuse
and rate-limit details.

## Try the retrieval

The bundled fixture starts with:

> How does animal orientation affect image-based weight estimation?

The leading matches should discuss fish pose, biomass, morphometrics, and
orientation correction. Filter the same question to `Aquaculture vision`,
2024, or `Rune demo proceedings` to see Rune metadata predicates applied
before the final ranking.

The public corpus starts with:

> How do language models retrieve and reason over scientific knowledge?

Its result titles open the original arXiv abstract pages. Counts and filters
come from the loaded catalog, so the interface always reflects the records
that Rune is actually serving.

Every result shows cosine similarity, title, abstract, authors, field, source,
and year. The results header separates model latency, Rune's own reported
search time, and end-to-end request time.

Searches are reflected in the page URL, including active filters and the
selected result count, so the **Copy search link** action restores the same
query on another visit. Up to five recent searches are kept in versioned local
browser storage. They never leave the device.

The interface uses the source-owned
[Canvas UI Droplets](https://canvasui.dev/docs/components/droplets) effect only
on the rain-window hero and a reduced-motion-safe loading treatment adapted
from the [beUI Loader](https://beui.dev/components/motion/loader). The search
workspace and results remain normal accessible HTML. The heavy rain component
is loaded separately from the initial page code, stops when off-screen, and
falls back cleanly when its experimental canvas path is unavailable.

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
| `POST` | `/embed/batch` | Up to 256 document or query vectors |

Text is capped at 8,192 characters. The UI route accepts queries between 2 and
1,000 characters, returns at most 20 results, and validates bounded year,
field, and source filters. The browser choices come from the active corpus
catalog.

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
- The bundled corpus is intentionally small so the default integration check
  stays fast. Use the snapshot workflow for a real 100,000-paper search.
- If a large corpus was already indexed, set `PAPER_SKIP_INGEST=1` so the
  launcher reuses it instead of rebuilding the collection.
- If a large import stopped partway through, keep the corpus unchanged and set
  `PAPER_RESUME=1` to continue after the verified indexed prefix.
