from __future__ import annotations

import argparse
import heapq
import json
import re
from collections.abc import Callable
from email.utils import parsedate_to_datetime
from pathlib import Path
from typing import Any

from ingestion.arxiv import (
    DEFAULT_CATALOG,
    DEFAULT_LIMIT,
    DEFAULT_OUTPUT,
    build_catalog,
    normalize_text,
    truncate_text,
    write_catalog,
    write_corpus,
)
from ingestion.ingest import Paper

DEFAULT_CATEGORY_PREFIX = "cs."


def load_snapshot(
    path: Path,
    *,
    limit: int,
    category_prefix: str = DEFAULT_CATEGORY_PREFIX,
    on_progress: Callable[[int, int], None] | None = None,
) -> list[Paper]:
    if limit < 1:
        raise ValueError("limit must be at least 1")
    if not category_prefix.strip():
        raise ValueError("category_prefix must not be blank")

    selected: list[tuple[float, int, Paper]] = []
    scanned = 0
    try:
        with path.open(encoding="utf-8") as snapshot:
            for line_number, line in enumerate(snapshot, start=1):
                if not line.strip():
                    continue
                scanned += 1
                try:
                    value = json.loads(line)
                    paper = paper_from_snapshot_record(value, category_prefix=category_prefix)
                except (json.JSONDecodeError, TypeError, ValueError) as error:
                    raise ValueError(
                        f"invalid arXiv snapshot record on line {line_number}: {error}"
                    ) from error
                if paper is not None:
                    item = (creation_timestamp(value), line_number, paper)
                    if len(selected) < limit:
                        heapq.heappush(selected, item)
                    elif item[:2] > selected[0][:2]:
                        heapq.heapreplace(selected, item)
                if on_progress is not None and scanned % 250_000 == 0:
                    on_progress(scanned, len(selected))
    except OSError as error:
        raise ValueError(f"could not read arXiv snapshot at {path}: {error}") from error

    if len(selected) < limit:
        raise ValueError(
            f"snapshot contained {len(selected):,} matching records; {limit:,} were requested"
        )
    if on_progress is not None:
        on_progress(scanned, len(selected))
    return [item[2] for item in sorted(selected, reverse=True)]


def paper_from_snapshot_record(
    value: object,
    *,
    category_prefix: str = DEFAULT_CATEGORY_PREFIX,
) -> Paper | None:
    if not isinstance(value, dict):
        raise TypeError("record must be an object")
    record: dict[str, Any] = value

    categories = required_string(record, "categories").split()
    matching_categories = [
        category for category in categories if category.startswith(category_prefix)
    ]
    if not matching_categories:
        return None

    arxiv_id = required_string(record, "id")
    created = first_created_date(record.get("versions"))
    year_match = re.search(r"\b(?:19|20)\d{2}\b", created)
    if year_match is None:
        raise ValueError(f"record {arxiv_id!r} has no valid creation year")

    safe_id = re.sub(r"[^A-Za-z0-9._-]", ".", arxiv_id)
    return Paper(
        id=f"arxiv-{safe_id}",
        title=truncate_text(required_string(record, "title"), 300),
        abstract=truncate_text(required_string(record, "abstract"), 8_000),
        authors=parse_authors(record),
        year=int(year_match.group()),
        field=matching_categories[0],
        source="arXiv",
        url=f"https://arxiv.org/abs/{arxiv_id}",
    )


def parse_authors(record: dict[str, Any]) -> list[str]:
    parsed = record.get("authors_parsed")
    authors: list[str] = []
    if isinstance(parsed, list):
        for author in parsed:
            if not isinstance(author, list):
                continue
            last = (
                normalize_text(author[0])
                if len(author) > 0 and isinstance(author[0], str)
                else ""
            )
            first = (
                normalize_text(author[1])
                if len(author) > 1 and isinstance(author[1], str)
                else ""
            )
            suffix = (
                normalize_text(author[2])
                if len(author) > 2 and isinstance(author[2], str)
                else ""
            )
            name = " ".join(part for part in (first, last, suffix) if part)
            if name:
                authors.append(name)
            if len(authors) == 20:
                break
    if authors:
        return authors

    raw_authors = required_string(record, "authors")
    authors = [
        normalize_text(author)
        for author in re.split(r"\s+and\s+", raw_authors)
        if normalize_text(author)
    ][:20]
    if not authors:
        raise ValueError("record has no authors")
    return authors


def first_created_date(value: object) -> str:
    if not isinstance(value, list) or not value:
        raise ValueError("versions must be a non-empty array")
    first = value[0]
    if not isinstance(first, dict):
        raise ValueError("first version must be an object")
    return required_string(first, "created")


def creation_timestamp(value: object) -> float:
    if not isinstance(value, dict):
        raise TypeError("record must be an object")
    created = first_created_date(value.get("versions"))
    try:
        return parsedate_to_datetime(created).timestamp()
    except (TypeError, ValueError) as error:
        raise ValueError(f"invalid version creation date {created!r}") from error


def required_string(record: dict[str, Any], field: str) -> str:
    value = record.get(field)
    if not isinstance(value, str) or not value.strip():
        raise ValueError(f"{field} must be a non-empty string")
    return normalize_text(value)


def positive_integer(value: str) -> int:
    parsed = int(value)
    if parsed < 1:
        raise argparse.ArgumentTypeError("must be at least 1")
    return parsed


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Build a Rune paper corpus from Cornell's official arXiv metadata snapshot."
    )
    parser.add_argument("snapshot", type=Path)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument("--catalog", type=Path, default=DEFAULT_CATALOG)
    parser.add_argument("--limit", type=positive_integer, default=DEFAULT_LIMIT)
    parser.add_argument("--category-prefix", default=DEFAULT_CATEGORY_PREFIX)
    return parser.parse_args()


def main() -> None:
    args = parse_args()

    def show_progress(scanned: int, selected: int) -> None:
        print(
            f"scanned {scanned:,} snapshot records; retained {selected:,}",
            flush=True,
        )

    papers = load_snapshot(
        args.snapshot,
        limit=args.limit,
        category_prefix=args.category_prefix,
        on_progress=show_progress,
    )
    write_corpus(args.output, papers)
    write_catalog(args.catalog, build_catalog(papers))
    print(f"wrote {len(papers):,} records to {args.output}")
    print(f"wrote corpus metadata to {args.catalog}")


if __name__ == "__main__":
    main()
