# wick system benchmarks

The system benchmark harness drives a release wick process through the public
HTTP API. It creates seeded datasets at runtime, records a versioned JSON
artifact, crashes the server after a flush, and verifies recovery from the same
data directory.

It does not set performance pass or fail thresholds. Shared CI machines are
useful for checking correctness and artifact compatibility, not for comparing
speed between commits.

## What one workload measures

Each workload records:

- dataset shape, seed, metric, selectivity, and SHA-256;
- client-side insertion rate and total build plus flush time;
- independent exact ground truth and Recall@k;
- client and wick search latency with P50, P95, and P99;
- successful queries, failed queries, and closed-loop QPS;
- peak and steady process RSS;
- allocated bytes on disk and bytes per active vector;
- aggregate record-cache hits, misses, evictions, dirty flushes, and hit rate;
- initial startup time;
- unclean restart time and recovered record count;
- commit, dirty state, OS, architecture, CPU model, Python, wick version,
  binary hash, build type, and compiler.

P50 appears with at least 2 samples, P95 with at least 20, and P99 with at
least 100. Percentiles use nearest-rank selection. Throughput counts only
successful operations. Failed searches remain visible in the artifact and
contribute zero recall.

## Install

From the repository root:

```console
cmake --preset release -DBUILD_TESTING=OFF -DWICK_BUILD_BENCHMARKS=OFF
cmake --build --preset release --target wick --parallel

python3 -m venv build/benchmark-venv
build/benchmark-venv/bin/python -m pip install \
  -e ./clients/python \
  -e './benchmarks/system[dev]'
```

The harness requires Python 3.11 or newer. It starts its own wick processes on
loopback ports and uses temporary data directories. It does not interfere with
the paper-search demo on ports 3000, 8000, or 8080.

## Profiles

| Profile | Purpose | Included workloads |
| --- | --- | --- |
| `smoke` | CI and quick local validation | 128 records, 32 dimensions, exact and HNSW cosine, 50% filter selectivity |
| `local` | First useful workstation baseline | 10,000 records, exact and HNSW cosine, 128 and 384 dimensions, filtered and unfiltered |
| `full` | Long baseline before optimization | 100,000 records, cosine and squared Euclidean, 128 through 768 dimensions, 1% through 100% selectivity |

The local and full profiles perform durable inserts through the current SDK.
`insert_many` groups client calls but wick still receives and commits one HTTP
request per record. Those profiles can take a long time on storage with high
sync latency.

Validate every checked-in profile:

```console
for profile in benchmarks/system/profiles/*.json; do
  build/benchmark-venv/bin/wick-bench validate-profile --profile "$profile"
done
```

## Run the smoke profile

Use the compiler label that built the binary:

```console
build/benchmark-venv/bin/wick-bench run \
  --profile benchmarks/system/profiles/smoke.json \
  --wick-binary build/release/wick \
  --output benchmarks/system/results/smoke-local.json \
  --repository . \
  --build-type Release \
  --compiler 'AppleClang 21.0.0'
```

Generated results under `benchmarks/system/results` are ignored by Git. This
prevents workstation-specific numbers and large future result sets from
entering the source history.

Run `local.json` or `full.json` by changing the profile and output paths.

## Artifact shape

The top-level JSON document contains:

| Field | Meaning |
| --- | --- |
| `schema_version` | Artifact contract version |
| `profile` | Name of the input profile |
| `status` | `success` or `failed` |
| `environment` | Source, binary, OS, CPU, compiler, and runtime identity |
| `runs` | Completed workload results |
| `error` | Failure detail when the profile did not complete |

A failed profile still writes an artifact with all fully completed workloads.
The command exits nonzero after the partial artifact is safely replaced.

## Reproducible comparisons

Use this checklist before treating two artifacts as comparable:

1. Start from a clean commit and record the same release build flags.
2. Use the same compiler, machine, power mode, and operating system.
3. Stop unrelated CPU, memory, and storage-heavy work.
4. Use the same profile file and confirm matching dataset hashes.
5. Run each side several times and retain every result.
6. Compare correctness and Recall@k before comparing speed.
7. Report changes in latency, throughput, RSS, disk use, and recovery together.

Do not compare a dirty artifact to a clean one or results with different
manifest fields as if they came from a controlled experiment.

The comparison command enforces that checklist for the fields the harness can
verify:

```console
build/benchmark-venv/bin/wick-bench compare \
  --baseline benchmarks/system/results/baseline.json \
  --candidate benchmarks/system/results/candidate.json
```

It refuses failed or dirty runs, different profiles, machines, operating
systems, compilers, Python versions, workload configurations, and dataset
hashes. A valid comparison reports deltas for Recall@k, build time, insertion
rate, QPS, client P50/P95/P99, peak RSS, disk bytes, and unclean recovery time.
The baseline and candidate commits and every sign convention are printed with
the table.

## Verification

```console
build/benchmark-venv/bin/ruff format --check benchmarks/system
build/benchmark-venv/bin/ruff check benchmarks/system
build/benchmark-venv/bin/mypy \
  benchmarks/system/src \
  benchmarks/system/tests
build/benchmark-venv/bin/pytest benchmarks/system/tests
```

CI runs these checks, builds only the release `wick` target, executes the smoke
profile, and retains the JSON output as a workflow artifact. CI does not run
the local or full profiles.

## Current limits

- datasets are synthetic; a pinned public ANN dataset is still planned;
- searches are closed-loop and do not model a fixed arrival rate;
- RSS sampling is periodic and may miss a very short spike;
- disk accounting uses allocated filesystem blocks when the platform exposes
  them;
- a loopback port is reserved immediately before wick starts, so another local
  process could claim it in that brief interval;
- metadata ground truth covers one deterministic equality partition;
- the harness measures the current per-record durable insert path, not a
  future transactional server-side batch API.
