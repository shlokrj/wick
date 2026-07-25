from __future__ import annotations

import os
from pathlib import Path

from rune_bench.resources import allocated_directory_bytes


def test_allocated_directory_bytes_counts_nested_files(tmp_path: Path) -> None:
    nested = tmp_path / "nested"
    nested.mkdir()
    (nested / "data.bin").write_bytes(b"x" * 1024)

    allocated = allocated_directory_bytes(tmp_path)
    assert allocated >= 1024
    if hasattr(os.stat_result, "st_blocks"):
        assert allocated % 512 == 0
