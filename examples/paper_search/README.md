# wick paper search

This example turns a natural-language research question into a normalized text
embedding, searches it against wick's cosine HNSW index, and displays ranked
papers with metadata filters and latency. It includes an original 18-paper
fixture for a fast first run and a reproducible path to 100,000 real public
arXiv paper records.

wick is the database and retrieval engine in this stack. The Python service
only generates embeddings, while the Next.js server route translates a browser
request into one embedding request and one wick search request.

```text
browser -> Next.js /api/search -> embedding service
                              -> wick /v1/collections/papers/search

papers.json -> ingestion command -> embedding service
                                -> Rune Python SDK -> wick

catalog.json ---------------------------> Next.js /api/status
```

## Quick start with Docker

From this directory:

```console
docker compose up --build
```

The first start downloads the Sentence Transformer model into the
`model-cache` volume, builds wick, and loads the corpus. Open
[http://127.0.0.1:3000](http://127.0.0.1:3000) when the frontend reports
healthy.

Compose also exposes wick on port 8080 and the embedding service on port 8000.
The `rune-data` volume preserves wick's database. Ingestion uses `--reset`, so
each Compose start replaces only the demo's `papers` collection.

Stop the stack with:

```console
docker compose down
```

Add `--volumes` only when you also want to remove the local wick data and model
cache.

## Production deployment

### Free options

For a temporary public demo, keep the local stack running and open a free
Cloudflare Quick Tunnel:

```console
brew install cloudflared
cloudflared tunnel --url http://127.0.0.1:3000
```

Cloudflare prints a public `trycloudflare.com` URL without requiring an account
or domain. The URL changes when the tunnel restarts, the computer must stay
awake, and Cloudflare explicitly limits Quick Tunnels to development and
testing. See the official
[Quick Tunnel documentation](https://developers.cloudflare.com/cloudflare-one/networks/connectors/cloudflare-tunnel/do-more-with-tunnels/trycloudflare/).

For an always-on deployment with no monthly compute bill, Oracle Cloud's
Always Free Ampere A1 allowance is large enough for this stack when capacity is
available. At the time of writing, the allowance includes 2 Arm OCPUs, 12 GiB
of memory, and 200 GB of combined boot and block storage in the account's home
region. Create an Ubuntu Arm instance, select only resources marked Always
Free, and follow the production steps below. Oracle generally requires a phone
number and credit card during signup but says the card is not charged unless
the account is upgraded. Check the current
[Always Free resource limits](https://docs.oracle.com/en-us/iaas/Content/FreeTier/freetier_topic-Always_Free_Resources.htm)
before creating the instance because free capacity is not guaranteed.

The Oracle route is the best zero-dollar host for the complete 100,000-paper
demo. The local Cloudflare route is easier when only a temporary shareable link
is needed. A custom domain may still cost money.

### Recommended paid option

The recommended first deployment is one Ubuntu 24.04 VPS with at least 2 vCPUs,
4 GiB of memory, and 80 GiB of SSD storage. A single machine fits this stack
better than a frontend-only platform because wick needs a persistent local
database volume and the embedding model must stay warm beside it. An 8 GiB
machine makes the first 100,000-paper import faster and leaves more build
headroom.

[DigitalOcean's 4 GiB Basic Droplet](https://www.digitalocean.com/pricing/droplets)
is the simplest default. Hetzner Cloud is also a good lower-cost VPS option.
The production Compose file keeps wick and the embedding service private,
persists both data and model downloads, resumes interrupted ingestion, and puts
only Caddy on the public network. Caddy obtains and renews HTTPS certificates
automatically once the domain points at the server.

1. Create the VPS, point the domain's `A` record at its public IP, and allow
   inbound TCP ports 22, 80, and 443.
2. Install Docker Engine and the Compose plugin using the
   [official Ubuntu guide](https://docs.docker.com/engine/install/ubuntu/).
3. Clone the repository on the server:

   ```console
   git clone https://github.com/shlokrj/wick.git
   cd wick
   ```

4. Generate or copy `arxiv-papers.json` and `arxiv-catalog.json` into
   `examples/paper_search/.demo-data` using the 100,000-paper workflow below.
5. Create the production environment file and replace the example domain:

   ```console
   cp examples/paper_search/.env.production.example \
      examples/paper_search/.env.production
   nano examples/paper_search/.env.production
   ```

6. Build and start the complete stack:

   ```console
   docker compose \
     --env-file examples/paper_search/.env.production \
     -f examples/paper_search/docker-compose.production.yml \
     up --build --detach
   ```

7. Follow the initial import and confirm all services become healthy:

   ```console
   docker compose \
     --env-file examples/paper_search/.env.production \
     -f examples/paper_search/docker-compose.production.yml \
     logs --follow ingest

   docker compose \
     --env-file examples/paper_search/.env.production \
     -f examples/paper_search/docker-compose.production.yml \
     ps
   ```

The first import can take a while on a CPU-only VPS. Later starts verify the
existing corpus prefix and resume only when records are missing. Before sharing
the site publicly, enable provider snapshots or backups for the Docker volume
and add a simple external uptime check for `/api/status`.

## Native local setup

The native launcher expects CMake, a C++20 compiler, Node.js 20 or newer,
Python 3.11–3.13, and curl. Python 3.12 is the recommended local runtime because
PyTorch wheel availability can lag behind new Python releases.

From the repository root, build wick:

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

Then start wick, the embedding service, ingestion, and Next.js together:

```console
./run_demo.sh
```

Open [http://127.0.0.1:3000](http://127.0.0.1:3000). The launcher owns its
child processes and stops them when it exits. wick and embedding-service logs
are written beneath the ignored `.demo-data` directory.

To use a different wick binary or Python environment:

```console
RUNE_BIN=/path/to/rune PYTHON_BIN=/path/to/python ./run_demo.sh
```

## Use 100,000 public papers

arXiv publishes a weekly metadata snapshot through its official
[Kaggle dataset](https://www.kaggle.com/datasets/Cornell-University/arxiv).
The descriptive metadata is CC0 and includes titles, abstracts, authors,
identifiers, and classifications. wick stores only that metadata and links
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
prefix. Later runs can reuse a complete persistent wick collection:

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
2024, or `Rune demo proceedings` to see metadata predicates applied
before the final ranking.

The public corpus starts with:

> How do language models retrieve and reason over scientific knowledge?

Its result titles open the original arXiv abstract pages. Counts and filters
come from the loaded catalog, so the interface always reflects the records
that wick is actually serving.

Every result shows cosine similarity, title, abstract, authors, field, source,
and year. The results header separates model latency, wick's own reported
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
| wick | Persistent vectors, metadata, HNSW indexing, filters, and ranking | 8080 |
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
