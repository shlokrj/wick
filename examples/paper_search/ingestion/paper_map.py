"""Build the compact 3D map of a corpus that the web interface draws.

Positions come from the stored embeddings, projected so that papers from the
same field sit together. Layers come from the HNSW snapshot on disk.

File layout, little endian: b"WICKMAP1", uint32 count, uint32 field count,
then for each record int16 x, y, z, uint8 field, uint8 top layer.
Field names are written next to it as JSON.
"""

from __future__ import annotations

import argparse
import json
import struct
from collections.abc import Sequence
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import Any

import httpx
import numpy as np
from numpy.typing import NDArray

MAGIC = b"WICKMAP1"
SNAPSHOT_HEADER_BYTES = 72
FloatArray = NDArray[np.float32]


def read_layers(snapshot: bytes) -> list[int]:
    """Read each node's top layer from a version 1 HNSW snapshot."""
    count = struct.unpack_from("<Q", snapshot, 24)[0]
    layers: list[int] = []
    offset = SNAPSHOT_HEADER_BYTES
    for _ in range(count):
        level = struct.unpack_from("<I", snapshot, offset)[0]
        offset += 8
        for _ in range(level + 1):
            neighbors = struct.unpack_from("<I", snapshot, offset)[0]
            offset += 4 + 8 * neighbors
        layers.append(level)
    if offset != len(snapshot):
        raise ValueError("the index snapshot has an unexpected size")
    return layers


def fetch_vectors(url: str, collection: str, ids: Sequence[str], workers: int = 8) -> FloatArray:
    def fetch(chunk: Sequence[str]) -> list[Any]:
        with httpx.Client(base_url=url, timeout=30) as client:
            rows = []
            for record_id in chunk:
                response = client.get(f"/v1/collections/{collection}/records/{record_id}")
                response.raise_for_status()
                body = response.json()
                rows.append(np.asarray(body.get("record", body)["vector"], dtype=np.float32))
            return rows

    size = max(1, -(-len(ids) // workers))
    chunks = [ids[start : start + size] for start in range(0, len(ids), size)]
    with ThreadPoolExecutor(workers) as pool:
        return np.stack([row for rows in pool.map(fetch, chunks) for row in rows])


def project(vectors: FloatArray, labels: NDArray[np.int64]) -> FloatArray:
    from sklearn.discriminant_analysis import LinearDiscriminantAnalysis

    points = LinearDiscriminantAnalysis(n_components=3).fit_transform(vectors, labels)
    points = (points - np.median(points, axis=0)) / points.std(axis=0)
    radius = np.linalg.norm(points, axis=1, keepdims=True)
    # Pull far outliers in so they do not shrink the rest of the map.
    return np.asarray(points / np.maximum(radius, 1e-6) * np.tanh(radius / 2.6), dtype=np.float32)


def write_map(path: Path, points: FloatArray, fields: list[int], layers: list[int]) -> None:
    rows = np.zeros(len(points), dtype=[("p", "<i2", (3,)), ("field", "u1"), ("layer", "u1")])
    rows["p"] = np.round(np.clip(points, -1, 1) * 32767)
    rows["field"] = fields
    rows["layer"] = layers
    header = MAGIC + struct.pack("<II", len(points), max(fields) + 1)
    path.write_bytes(header + rows.tobytes())


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--corpus", type=Path, required=True)
    parser.add_argument("--snapshot", type=Path, required=True, help="path to index.bin")
    parser.add_argument("--url", default="http://127.0.0.1:8080")
    parser.add_argument("--collection", default="papers")
    parser.add_argument("--output", type=Path, default=Path("frontend/public/papers.map"))
    args = parser.parse_args()

    corpus = json.loads(args.corpus.read_text(encoding="utf-8"))
    papers = corpus["papers"] if isinstance(corpus, dict) else corpus
    layers = read_layers(args.snapshot.read_bytes())
    if len(layers) != len(papers):
        raise SystemExit("the corpus and the index have different record counts")

    names = sorted({paper["field"] for paper in papers})
    fields = [names.index(paper["field"]) for paper in papers]
    vectors = fetch_vectors(args.url, args.collection, [paper["id"] for paper in papers])
    args.output.parent.mkdir(parents=True, exist_ok=True)
    write_map(args.output, project(vectors, np.asarray(fields)), fields, layers)
    args.output.with_suffix(".json").write_text(json.dumps(names) + "\n", encoding="utf-8")
    print(f"wrote {len(papers)} papers to {args.output}")


if __name__ == "__main__":
    main()
