from __future__ import annotations

import hashlib
import platform
import subprocess
import sys
from datetime import UTC, datetime
from pathlib import Path

from rune_bench.schema import EnvironmentManifest


def environment_manifest(
    *,
    repository: Path,
    rune_binary: Path,
    rune_version: str,
    build_type: str,
    compiler: str,
) -> EnvironmentManifest:
    return EnvironmentManifest(
        generated_at=datetime.now(UTC),
        git_commit=_git_output(repository, "rev-parse", "HEAD", fallback="unknown"),
        git_dirty=bool(_git_output(repository, "status", "--porcelain", fallback="dirty")),
        operating_system=f"{platform.system()} {platform.release()}",
        architecture=platform.machine() or "unknown",
        cpu=platform.processor() or "unknown",
        python_version=platform.python_version(),
        rune_version=rune_version,
        rune_binary_sha256=_file_sha256(rune_binary),
        build_type=build_type,
        compiler=compiler,
    )


def _git_output(repository: Path, *arguments: str, fallback: str) -> str:
    try:
        result = subprocess.run(
            ["git", *arguments],
            cwd=repository,
            check=True,
            capture_output=True,
            text=True,
            timeout=10.0,
        )
    except (OSError, subprocess.SubprocessError):
        return fallback
    return result.stdout.strip()


def _file_sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as binary:
        for chunk in iter(lambda: binary.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def default_compiler_label() -> str:
    return f"unknown (Python {sys.version_info.major}.{sys.version_info.minor} runner)"
