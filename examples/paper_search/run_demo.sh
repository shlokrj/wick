#!/usr/bin/env bash

set -euo pipefail

demo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_dir="$(cd "${demo_dir}/../.." && pwd)"
wick_bin="${WICK_BIN:-${repo_dir}/build/release/wick}"
python_bin="${PYTHON_BIN:-${demo_dir}/.venv/bin/python}"
state_dir="${demo_dir}/.demo-data"
corpus_path="${PAPER_CORPUS_PATH:-${demo_dir}/data/papers.json}"
catalog_path="${PAPER_CATALOG_PATH:-${demo_dir}/data/catalog.json}"
skip_ingest="${PAPER_SKIP_INGEST:-0}"
resume_ingest="${PAPER_RESUME:-0}"
paper_batch_size="${PAPER_BATCH_SIZE:-256}"

if [[ ! -x "${wick_bin}" ]]; then
  echo "wick release binary not found at ${wick_bin}." >&2
  echo "Run: cmake --preset release && cmake --build --preset release --parallel" >&2
  exit 1
fi

if [[ ! -x "${python_bin}" ]]; then
  echo "Demo Python environment not found at ${python_bin}." >&2
  echo "Follow the native setup steps in examples/paper_search/README.md." >&2
  exit 1
fi

if [[ ! -d "${demo_dir}/frontend/node_modules" ]]; then
  echo "Frontend dependencies are missing." >&2
  echo "Run: cd examples/paper_search/frontend && npm install" >&2
  exit 1
fi

if [[ ! -f "${corpus_path}" ]]; then
  echo "Paper corpus not found at ${corpus_path}." >&2
  exit 1
fi

if [[ ! -f "${catalog_path}" ]]; then
  echo "Paper catalog not found at ${catalog_path}." >&2
  exit 1
fi

corpus_path="$(cd "$(dirname "${corpus_path}")" && pwd)/$(basename "${corpus_path}")"
catalog_path="$(cd "$(dirname "${catalog_path}")" && pwd)/$(basename "${catalog_path}")"

mkdir -p "${state_dir}"

wick_pid=""
embedding_pid=""

cleanup() {
  if [[ -n "${embedding_pid}" ]]; then
    kill "${embedding_pid}" 2>/dev/null || true
  fi
  if [[ -n "${wick_pid}" ]]; then
    kill "${wick_pid}" 2>/dev/null || true
  fi
  wait "${embedding_pid}" "${wick_pid}" 2>/dev/null || true
}
trap cleanup EXIT INT TERM

wait_for() {
  local name="$1"
  local url="$2"
  local attempts="$3"
  for ((attempt = 1; attempt <= attempts; attempt++)); do
    if curl --fail --silent "${url}" >/dev/null 2>&1; then
      return 0
    fi
    sleep 1
  done
  echo "${name} did not become ready at ${url}." >&2
  return 1
}

"${wick_bin}" serve \
  --host 127.0.0.1 \
  --port 8080 \
  --data-dir "${state_dir}/wick" \
  >"${state_dir}/wick.log" 2>&1 &
wick_pid="$!"

(
  cd "${demo_dir}"
  "${python_bin}" -m uvicorn embedding_service.app:app --host 127.0.0.1 --port 8000
) >"${state_dir}/embeddings.log" 2>&1 &
embedding_pid="$!"

wait_for "wick" "http://127.0.0.1:8080/v1/health" 30
wait_for "Embedding service" "http://127.0.0.1:8000/health" 300

if [[ "${skip_ingest}" != "1" ]]; then
  ingestion_mode="--reset"
  if [[ "${resume_ingest}" == "1" ]]; then
    ingestion_mode="--resume"
  fi
  (
    cd "${demo_dir}"
    "${python_bin}" -m ingestion.ingest \
      --corpus "${corpus_path}" \
      --batch-size "${paper_batch_size}" \
      "${ingestion_mode}"
  )
fi

echo
echo "wick paper search is ready at http://127.0.0.1:3000"
echo "Press Ctrl-C to stop all services."
echo

cd "${demo_dir}/frontend"
PAPER_CATALOG_PATH="${catalog_path}" npm run dev
