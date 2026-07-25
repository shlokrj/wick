from __future__ import annotations

import json
from pathlib import Path

from ingestion.snapshot import load_snapshot, paper_from_snapshot_record


def snapshot_record(record_id: str, category: str, year: int) -> dict[str, object]:
    return {
        "id": record_id,
        "authors": "Ada Lovelace and Grace Hopper",
        "title": f"Paper {record_id}",
        "abstract": "A public research abstract.",
        "categories": category,
        "versions": [{"version": "v1", "created": f"Mon, 1 Jan {year} 12:00:00 GMT"}],
        "authors_parsed": [
            ["Lovelace", "Ada", ""],
            ["Hopper", "Grace", ""],
        ],
    }


def test_converts_snapshot_metadata_to_a_paper() -> None:
    paper = paper_from_snapshot_record(
        snapshot_record("2401.00001", "stat.ML cs.LG", 2024)
    )

    assert paper is not None
    assert paper.id == "arxiv-2401.00001"
    assert paper.field == "cs.LG"
    assert paper.authors == ["Ada Lovelace", "Grace Hopper"]
    assert paper.url == "https://arxiv.org/abs/2401.00001"


def test_keeps_the_latest_matching_snapshot_records(tmp_path: Path) -> None:
    snapshot = tmp_path / "arxiv.json"
    values = [
        snapshot_record("one", "cs.AI", 2020),
        snapshot_record("math", "math.NA", 2021),
        snapshot_record("two", "cs.IR", 2022),
        snapshot_record("three", "cs.DB", 2023),
        snapshot_record("legacy", "cs.AI", 1999),
    ]
    snapshot.write_text(
        "\n".join(json.dumps(value) for value in values) + "\n",
        encoding="utf-8",
    )

    papers = load_snapshot(snapshot, limit=2)

    assert [paper.id for paper in papers] == ["arxiv-three", "arxiv-two"]
