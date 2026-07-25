from __future__ import annotations

from urllib.parse import parse_qs

import httpx

from ingestion.arxiv import build_catalog, harvest_arxiv, parse_arxiv_page

PAGE_ONE = b"""<?xml version="1.0" encoding="UTF-8"?>
<feed xmlns="http://www.w3.org/2005/Atom"
      xmlns:opensearch="http://a9.com/-/spec/opensearch/1.1/"
      xmlns:arxiv="http://arxiv.org/schemas/atom">
  <opensearch:totalResults>2</opensearch:totalResults>
  <entry>
    <id>https://arxiv.org/abs/2401.00001v2</id>
    <published>2024-01-02T12:00:00Z</published>
    <title>
      Meaning based retrieval
      for public research
    </title>
    <summary>Dense vectors improve scientific discovery.</summary>
    <author><name>Ada Lovelace</name></author>
    <author><name>Grace Hopper</name></author>
    <arxiv:primary_category term="cs.IR" />
  </entry>
</feed>
"""

PAGE_TWO = b"""<?xml version="1.0" encoding="UTF-8"?>
<feed xmlns="http://www.w3.org/2005/Atom"
      xmlns:opensearch="http://a9.com/-/spec/opensearch/1.1/"
      xmlns:arxiv="http://arxiv.org/schemas/atom">
  <opensearch:totalResults>2</opensearch:totalResults>
  <entry>
    <id>https://arxiv.org/abs/cs/9901001v1</id>
    <published>1999-01-01T12:00:00Z</published>
    <title>Machine intelligence</title>
    <summary>Machines can reason over symbolic descriptions.</summary>
    <author><name>Alan Turing</name></author>
    <arxiv:primary_category term="cs.AI" />
  </entry>
</feed>
"""


def test_parses_arxiv_metadata() -> None:
    page = parse_arxiv_page(PAGE_ONE)

    assert page.total_results == 2
    assert len(page.papers) == 1
    paper = page.papers[0]
    assert paper.id == "arxiv-2401.00001"
    assert paper.title == "Meaning based retrieval for public research"
    assert paper.authors == ["Ada Lovelace", "Grace Hopper"]
    assert paper.field == "cs.IR"
    assert paper.url == "https://arxiv.org/abs/2401.00001"


def test_harvests_paginated_arxiv_records() -> None:
    queries: list[dict[str, list[str]]] = []

    def handler(request: httpx.Request) -> httpx.Response:
        query = parse_qs(request.url.query.decode())
        queries.append(query)
        page = PAGE_TWO if query.get("start") == ["1"] else PAGE_ONE
        return httpx.Response(200, content=page)

    with httpx.Client(
        base_url="https://arxiv.test/api/query",
        transport=httpx.MockTransport(handler),
    ) as client:
        papers = harvest_arxiv(
            client,
            limit=2,
            categories=["cs.AI"],
            page_size=1,
            request_interval=3.0,
            sleep=lambda _: None,
        )

    assert [paper.id for paper in papers] == ["arxiv-2401.00001", "arxiv-cs.9901001"]
    assert queries[0]["search_query"] == ["cat:cs.AI"]
    assert queries[0]["start"] == ["0"]
    assert queries[0]["max_results"] == ["1"]
    assert queries[1]["start"] == ["1"]


def test_builds_dynamic_catalog_from_public_records() -> None:
    papers = parse_arxiv_page(PAGE_ONE).papers + parse_arxiv_page(PAGE_TWO).papers

    catalog = build_catalog(papers)

    assert catalog.kind == "public"
    assert catalog.label == "public arXiv computer science"
    assert catalog.records == 2
    assert catalog.years == [2024, 1999]
    assert catalog.fields == ["cs.AI", "cs.IR"]
    assert catalog.sources == ["arXiv"]
