from __future__ import annotations

import argparse
import json
import uuid

import numpy as np

from rune_client import Filter, RecordInput, RuneClient


def main() -> None:
    parser = argparse.ArgumentParser(description="Run the Rune Python SDK example")
    parser.add_argument("--url", default="http://127.0.0.1:8080")
    arguments = parser.parse_args()

    collection = f"python-demo-{uuid.uuid4().hex[:8]}"
    with RuneClient(arguments.url) as client:
        health = client.health()
        print(f"connected: rune {health.version}")
        created = client.create_collection(
            name=collection,
            dimensions=3,
            distance_metric="euclidean",
            index_type="hnsw",
            m=8,
            ef_construction=64,
            ef_search=32,
            seed=2026,
        )
        print(f"collection: {created.name} ({created.index.type})")

        try:
            inserted = client.insert_many(
                collection=collection,
                records=[
                    RecordInput(
                        id="fish-pose",
                        vector=[1.0, 0.0, 0.0],
                        metadata={
                            "title": "Pose-aware fish biomass estimation",
                            "field": "biology",
                            "year": 2026,
                        },
                    ),
                    RecordInput(
                        id="aquaculture-vision",
                        vector=[0.9, 0.1, 0.0],
                        metadata={
                            "title": "Computer vision for aquaculture",
                            "field": "biology",
                            "year": 2025,
                        },
                    ),
                    RecordInput(
                        id="particle-study",
                        vector=[0.0, 1.0, 0.0],
                        metadata={
                            "title": "Particle interaction study",
                            "field": "physics",
                            "year": 2026,
                        },
                    ),
                ],
            )
            print(f"batch inserted: {len(inserted)} records")

            response = client.search(
                collection=collection,
                vector=np.array([1.0, 0.0, 0.0], dtype=np.float32),
                top_k=3,
                filter=Filter.all_of(
                    Filter.eq("field", "biology"),
                    Filter.gte("year", 2024),
                ),
                include_metadata=True,
                ef_search=32,
            )
            print(f"search time: {response.search_time_ms:.3f} ms")
            print(
                json.dumps(
                    [result.model_dump(mode="json") for result in response.results],
                    indent=2,
                )
            )
        finally:
            client.delete_collection(collection)
            print(f"cleaned up: {collection}")


if __name__ == "__main__":
    main()
