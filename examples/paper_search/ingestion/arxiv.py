from __future__ import annotations

import argparse
import json
import re
import time
from collections.abc import Callable, Sequence
from datetime import UTC, datetime
from pathlib import Path
from xml.etree import ElementTree

import httpx
from pydantic import Field

from ingestion.ingest import DemoModel, Paper

DEFAULT_ARXIV_URL = "https://export.arxiv.org/api/query"
DEFAULT_OUTPUT = Path(__file__).resolve().parent.parent / ".demo-data" / "arxiv-papers.json"
DEFAULT_CATALOG = Path(__file__).resolve().parent.parent / ".demo-data" / "arxiv-catalog.json"
DEFAULT_LIMIT = 100_000
DEFAULT_CATEGORIES = (
    "cs.AI",
    "cs.CL",
    "cs.CV",
    "cs.DB",
    "cs.DC",
    "cs.IR",
    "cs.LG",
    "cs.NE",
    "cs.RO",
    "cs.SE",
    "cs.CR",
    "cs.HC",
    "cs.NI",
    "cs.SY",
    "cs.DS",
)
DEFAULT_PAGE_SIZE = 1_000
MAX_RESULTS_PER_QUERY = 30_000
MAX_RECORDS_PER_CATEGORY = 10_000
MIN_REQUEST_INTERVAL_SECONDS = 3.0
USER_AGENT = "rune-paper-search/0.1 (https://github.com/shlokrj/rune)"

ATOM_NAMESPACE = "http://www.w3.org/2005/Atom"
ARXIV_NAMESPACE = "http://arxiv.org/schemas/atom"
OPENSEARCH_NAMESPACE = "http://a9.com/-/spec/opensearch/1.1/"
NAMESPACES = {
    "atom": ATOM_NAMESPACE,
    "arxiv": ARXIV_NAMESPACE,
    "opensearch": OPENSEARCH_NAMESPACE,
}


class ArxivPage(DemoModel):
    papers: list[Paper]
    total_results: int = Field(ge=0)


class CorpusCatalog(DemoModel):
    schema_version: int = 1
    kind: str
    label: str
    records: int = Field(ge=1)
    years: list[int]
    fields: list[str]
    sources: list[str]
    default_query: str
    attribution_label: str
    attribution_url: str
    license_label: str
    license_url: str
    generated_at: str


def parse_arxiv_page(payload: bytes) -> ArxivPage:
    try:
        root = ElementTree.fromstring(payload)
    except ElementTree.ParseError as error:
        raise ValueError("arXiv returned invalid XML") from error

    total_text = root.findtext("opensearch:totalResults", default="0", namespaces=NAMESPACES)
    try:
        total_results = int(total_text)
    except ValueError as error:
        raise ValueError("arXiv returned an invalid result count") from error

    papers = [
        parse_arxiv_entry(entry)
        for entry in root.findall("atom:entry", NAMESPACES)
    ]
    return ArxivPage(papers=papers, total_results=total_results)


def parse_arxiv_entry(entry: ElementTree.Element) -> Paper:
    entry_url = require_text(entry, "atom:id")
    arxiv_id = re.sub(r"v\d+$", "", entry_url.rstrip("/").split("/abs/", 1)[-1])
    published = require_text(entry, "atom:published")
    category = entry.find("arxiv:primary_category", NAMESPACES)
    field = normalize_text(category.attrib.get("term", "")) if category is not None else ""
    if not field:
        raise ValueError(f"arXiv record {arxiv_id!r} has no primary category")

    authors = [
        name
        for author in entry.findall("atom:author", NAMESPACES)
        if (name := optional_text(author, "atom:name"))
    ][:20]
    if not authors:
        raise ValueError(f"arXiv record {arxiv_id!r} has no author")

    try:
        year = int(published[:4])
    except ValueError as error:
        raise ValueError(f"arXiv record {arxiv_id!r} has an invalid publication date") from error

    safe_id = re.sub(r"[^A-Za-z0-9._-]", ".", arxiv_id)
    return Paper(
        id=f"arxiv-{safe_id}",
        title=truncate_text(require_text(entry, "atom:title"), 300),
        abstract=truncate_text(require_text(entry, "atom:summary"), 8_000),
        authors=authors,
        year=year,
        field=truncate_text(field, 100),
        source="arXiv",
        url=f"https://arxiv.org/abs/{arxiv_id}",
    )


def harvest_arxiv(
    client: httpx.Client,
    *,
    limit: int,
    categories: Sequence[str] = DEFAULT_CATEGORIES,
    page_size: int = DEFAULT_PAGE_SIZE,
    request_interval: float = MIN_REQUEST_INTERVAL_SECONDS,
    max_retries: int = 5,
    sleep: Callable[[float], None] = time.sleep,
    clock: Callable[[], float] = time.monotonic,
    on_progress: Callable[[int, str], None] | None = None,
) -> list[Paper]:
    if limit < 1:
        raise ValueError("limit must be at least 1")
    if not categories or any(not category.strip() for category in categories):
        raise ValueError("at least one non-empty arXiv category is required")
    if not 1 <= page_size <= DEFAULT_PAGE_SIZE:
        raise ValueError(f"page_size must be between 1 and {DEFAULT_PAGE_SIZE}")
    if request_interval < MIN_REQUEST_INTERVAL_SECONDS:
        raise ValueError(
            f"request_interval must be at least {MIN_REQUEST_INTERVAL_SECONDS:g} seconds"
        )
    if max_retries < 1:
        raise ValueError("max_retries must be at least 1")

    papers: list[Paper] = []
    seen_ids: set[str] = set()
    last_request_at: float | None = None

    for category in categories:
        category = category.strip()
        start = 0
        accepted_from_category = 0
        category_target = min(MAX_RECORDS_PER_CATEGORY, limit - len(papers))

        while accepted_from_category < category_target and len(papers) < limit:
            requested = min(
                page_size,
                category_target - accepted_from_category,
                limit - len(papers),
            )
            params = {
                "search_query": f"cat:{category}",
                "start": str(start),
                "max_results": str(requested),
                "sortBy": "submittedDate",
                "sortOrder": "descending",
            }
            response, last_request_at = request_page(
                client,
                params=params,
                last_request_at=last_request_at,
                request_interval=request_interval,
                max_retries=max_retries,
                sleep=sleep,
                clock=clock,
            )
            page = parse_arxiv_page(response.content)
            if not page.papers:
                break

            for paper in page.papers:
                if paper.id in seen_ids:
                    continue
                seen_ids.add(paper.id)
                papers.append(paper)
                accepted_from_category += 1
                if accepted_from_category == category_target or len(papers) == limit:
                    break

            start += len(page.papers)
            if on_progress is not None:
                on_progress(len(papers), category)
            available = min(page.total_results, MAX_RESULTS_PER_QUERY)
            if start >= available:
                break

        if len(papers) == limit:
            break

    if len(papers) < limit:
        raise ValueError(
            f"arXiv categories produced {len(papers):,} unique records; "
            f"{limit:,} were requested"
        )
    return papers


def request_page(
    client: httpx.Client,
    *,
    params: dict[str, str],
    last_request_at: float | None,
    request_interval: float,
    max_retries: int,
    sleep: Callable[[float], None],
    clock: Callable[[], float],
) -> tuple[httpx.Response, float]:
    response: httpx.Response | None = None
    requested_at = last_request_at

    for attempt in range(max_retries):
        if requested_at is not None:
            remaining = request_interval - (clock() - requested_at)
            if remaining > 0:
                sleep(remaining)
        requested_at = clock()

        try:
            response = client.get(str(client.base_url).rstrip("/"), params=params)
        except httpx.TransportError:
            if attempt + 1 == max_retries:
                raise
            continue

        if response.status_code == 429 or response.status_code >= 500:
            if attempt + 1 == max_retries:
                response.raise_for_status()
            retry_after = parse_retry_after(response.headers.get("retry-after"))
            if retry_after > request_interval:
                sleep(retry_after - request_interval)
            continue
        response.raise_for_status()
        return response, requested_at

    if response is not None:
        response.raise_for_status()
    raise RuntimeError("arXiv request did not produce a response")


def build_catalog(papers: list[Paper]) -> CorpusCatalog:
    return CorpusCatalog(
        kind="public",
        label="public arXiv computer science",
        records=len(papers),
        years=sorted({paper.year for paper in papers}, reverse=True),
        fields=sorted({paper.field for paper in papers}),
        sources=sorted({paper.source for paper in papers}),
        default_query="How do language models retrieve and reason over scientific knowledge?",
        attribution_label="Paper metadata from arXiv",
        attribution_url="https://arxiv.org/",
        license_label="CC0 metadata",
        license_url="https://info.arxiv.org/help/api/tou.html",
        generated_at=datetime.now(UTC).isoformat(timespec="seconds").replace("+00:00", "Z"),
    )


def write_corpus(path: Path, papers: list[Paper]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(f"{path.suffix}.tmp")
    with temporary.open("w", encoding="utf-8") as output:
        output.write("[\n")
        for index, paper in enumerate(papers):
            if index:
                output.write(",\n")
            json.dump(
                paper.model_dump(mode="json"),
                output,
                ensure_ascii=False,
                separators=(",", ":"),
            )
        output.write("\n]\n")
    temporary.replace(path)


def write_catalog(path: Path, catalog: CorpusCatalog) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(f"{path.suffix}.tmp")
    temporary.write_text(
        json.dumps(catalog.model_dump(mode="json"), indent=2, ensure_ascii=False) + "\n",
        encoding="utf-8",
    )
    temporary.replace(path)


def normalize_text(value: str) -> str:
    return re.sub(r"\s+", " ", value).strip()


def truncate_text(value: str, limit: int) -> str:
    normalized = normalize_text(value)
    if len(normalized) <= limit:
        return normalized
    shortened = normalized[: limit - 3].rsplit(" ", 1)[0].rstrip(" ,.;:")
    return f"{shortened or normalized[: limit - 3]}..."


def require_text(element: ElementTree.Element, path: str) -> str:
    value = optional_text(element, path)
    if not value:
        raise ValueError(f"arXiv metadata is missing {path.split(':')[-1]}")
    return value


def optional_text(element: ElementTree.Element, path: str) -> str:
    return normalize_text(element.findtext(path, default="", namespaces=NAMESPACES))


def parse_retry_after(value: str | None) -> float:
    if value is None:
        return 0.0
    try:
        return max(0.0, float(value))
    except ValueError:
        return 0.0


def positive_integer(value: str) -> int:
    parsed = int(value)
    if parsed < 1:
        raise argparse.ArgumentTypeError("must be at least 1")
    return parsed


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Harvest public arXiv metadata for Rune's paper-search demo."
    )
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument("--catalog", type=Path, default=DEFAULT_CATALOG)
    parser.add_argument("--limit", type=positive_integer, default=DEFAULT_LIMIT)
    parser.add_argument(
        "--category",
        dest="categories",
        action="append",
        help="arXiv category to include; repeat to override the default category set",
    )
    parser.add_argument("--page-size", type=positive_integer, default=DEFAULT_PAGE_SIZE)
    parser.add_argument("--arxiv-url", default=DEFAULT_ARXIV_URL)
    parser.add_argument("--timeout", type=float, default=120.0)
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    categories = DEFAULT_CATEGORIES if args.categories is None else tuple(args.categories)

    def show_progress(count: int, category: str) -> None:
        print(
            f"harvested {count:,} / {args.limit:,} paper records through {category}",
            flush=True,
        )

    with httpx.Client(
        base_url=args.arxiv_url,
        headers={"user-agent": USER_AGENT},
        timeout=args.timeout,
    ) as client:
        papers = harvest_arxiv(
            client,
            limit=args.limit,
            categories=categories,
            page_size=args.page_size,
            on_progress=show_progress,
        )

    catalog = build_catalog(papers)
    write_corpus(args.output, papers)
    write_catalog(args.catalog, catalog)
    print(f"wrote {len(papers):,} records to {args.output}")
    print(f"wrote corpus metadata to {args.catalog}")


if __name__ == "__main__":
    main()
