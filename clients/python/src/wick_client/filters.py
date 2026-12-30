from __future__ import annotations

from copy import deepcopy
from dataclasses import dataclass
from numbers import Real
from typing import Any

from wick_client._validation import (
    MAX_FILTER_DEPTH,
    MAX_FILTER_NODES,
    MetadataScalar,
    MetadataValue,
    normalize_metadata_value,
    validate_metadata_field,
)


@dataclass(frozen=True, slots=True)
class Filter:
    """An immutable, validated wick metadata-filter expression."""

    _expression: dict[str, Any]
    _depth: int
    _nodes: int

    @classmethod
    def _predicate(
        cls,
        field: str,
        operator: str,
        value: object,
    ) -> Filter:
        normalized_field = validate_metadata_field(field)
        normalized_value = normalize_metadata_value(value, normalized_field)
        return cls(
            {
                "field": normalized_field,
                "operator": operator,
                "value": normalized_value,
            },
            1,
            1,
        )

    @classmethod
    def eq(cls, field: str, value: MetadataValue) -> Filter:
        return cls._predicate(field, "eq", value)

    @classmethod
    def neq(cls, field: str, value: MetadataValue) -> Filter:
        return cls._predicate(field, "neq", value)

    @classmethod
    def gt(cls, field: str, value: int | float) -> Filter:
        return cls._ordered(field, "gt", value)

    @classmethod
    def gte(cls, field: str, value: int | float) -> Filter:
        return cls._ordered(field, "gte", value)

    @classmethod
    def lt(cls, field: str, value: int | float) -> Filter:
        return cls._ordered(field, "lt", value)

    @classmethod
    def lte(cls, field: str, value: int | float) -> Filter:
        return cls._ordered(field, "lte", value)

    @classmethod
    def _ordered(cls, field: str, operator: str, value: object) -> Filter:
        if isinstance(value, bool) or not isinstance(value, Real):
            raise ValueError("ordered comparisons require a numeric value")
        return cls._predicate(field, operator, value)

    @classmethod
    def in_(cls, field: str, values: list[MetadataScalar] | tuple[MetadataScalar, ...]) -> Filter:
        if not isinstance(values, (list, tuple)):
            raise ValueError("in requires an array value")
        return cls._predicate(field, "in", values)

    @classmethod
    def not_in(
        cls,
        field: str,
        values: list[MetadataScalar] | tuple[MetadataScalar, ...],
    ) -> Filter:
        if not isinstance(values, (list, tuple)):
            raise ValueError("not_in requires an array value")
        return cls._predicate(field, "not_in", values)

    @classmethod
    def contains(cls, field: str, value: MetadataScalar) -> Filter:
        if isinstance(value, (list, tuple, dict)):
            raise ValueError("contains requires a primitive value")
        return cls._predicate(field, "contains", value)

    @classmethod
    def exists(cls, field: str, value: bool = True) -> Filter:
        if not isinstance(value, bool):
            raise ValueError("exists requires a boolean value")
        return cls._predicate(field, "exists", value)

    @classmethod
    def all_of(cls, *children: Filter) -> Filter:
        return cls._logical("and", children)

    @classmethod
    def any_of(cls, *children: Filter) -> Filter:
        return cls._logical("or", children)

    @classmethod
    def not_(cls, child: Filter) -> Filter:
        if not isinstance(child, Filter):
            raise ValueError("not requires one Filter child")
        return cls._compose({"not": child.to_dict()}, child._depth + 1, child._nodes + 1)

    @classmethod
    def _logical(cls, operator: str, children: tuple[Filter, ...]) -> Filter:
        if not children:
            raise ValueError("and and or require at least one child")
        if any(not isinstance(child, Filter) for child in children):
            raise ValueError("logical filters require Filter children")
        depth = 1 + max(child._depth for child in children)
        nodes = 1 + sum(child._nodes for child in children)
        return cls._compose(
            {operator: [child.to_dict() for child in children]},
            depth,
            nodes,
        )

    @classmethod
    def _compose(cls, expression: dict[str, Any], depth: int, nodes: int) -> Filter:
        if depth > MAX_FILTER_DEPTH:
            raise ValueError(f"filter must not exceed depth {MAX_FILTER_DEPTH}")
        if nodes > MAX_FILTER_NODES:
            raise ValueError(f"filter must not exceed {MAX_FILTER_NODES} nodes")
        return cls(expression, depth, nodes)

    def to_dict(self) -> dict[str, Any]:
        """Return a detached JSON-compatible filter object."""

        return deepcopy(self._expression)
