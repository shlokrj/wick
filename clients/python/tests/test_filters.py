from __future__ import annotations

import pytest

from wick_client import Filter


def test_filter_builders_emit_every_supported_predicate() -> None:
    filters = [
        Filter.eq("field", "biology"),
        Filter.neq("field", "physics"),
        Filter.gt("year", 2020),
        Filter.gte("year", 2024),
        Filter.lt("citations", 100),
        Filter.lte("score", 0.9),
        Filter.in_("source", ["journal", "conference"]),
        Filter.not_in("status", ["draft"]),
        Filter.contains("abstract", "fish"),
        Filter.exists("doi"),
        Filter.exists("withdrawn", False),
    ]

    assert [item.to_dict()["operator"] for item in filters] == [
        "eq",
        "neq",
        "gt",
        "gte",
        "lt",
        "lte",
        "in",
        "not_in",
        "contains",
        "exists",
        "exists",
    ]
    assert filters[-1].to_dict()["value"] is False


def test_logical_filters_are_nested_and_detached() -> None:
    expression = Filter.all_of(
        Filter.eq("field", "biology"),
        Filter.any_of(
            Filter.gte("year", 2024),
            Filter.not_(Filter.exists("withdrawn")),
        ),
    )

    serialized = expression.to_dict()
    assert serialized == {
        "and": [
            {"field": "field", "operator": "eq", "value": "biology"},
            {
                "or": [
                    {"field": "year", "operator": "gte", "value": 2024},
                    {
                        "not": {
                            "field": "withdrawn",
                            "operator": "exists",
                            "value": True,
                        }
                    },
                ]
            },
        ]
    }
    serialized["and"] = []
    assert expression.to_dict()["and"] != []


@pytest.mark.parametrize(
    "builder",
    [
        lambda: Filter.gt("year", True),
        lambda: Filter.in_("year", "2024"),  # type: ignore[arg-type]
        lambda: Filter.contains("tags", ["vision"]),  # type: ignore[arg-type]
        lambda: Filter.exists("year", 1),  # type: ignore[arg-type]
        lambda: Filter.all_of(),
        lambda: Filter.not_("invalid"),  # type: ignore[arg-type]
    ],
)
def test_filter_builders_reject_invalid_operands(builder: object) -> None:
    assert callable(builder)
    with pytest.raises(ValueError):
        builder()


def test_filter_builder_enforces_depth_and_node_limits() -> None:
    expression = Filter.eq("year", 2026)
    for _ in range(7):
        expression = Filter.not_(expression)
    with pytest.raises(ValueError, match="depth"):
        Filter.not_(expression)

    children = tuple(Filter.eq(f"field-{index}", index) for index in range(64))
    with pytest.raises(ValueError, match="nodes"):
        Filter.all_of(*children)
