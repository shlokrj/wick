from __future__ import annotations

import argparse
import sys
from pathlib import Path

from pydantic import ValidationError

from rune_bench.manifest import default_compiler_label
from rune_bench.runner import BenchmarkFailedError, run_profile
from rune_bench.schema import BenchmarkProfile


def main() -> None:
    parser = _parser()
    arguments = parser.parse_args()

    try:
        profile = BenchmarkProfile.model_validate_json(
            arguments.profile.read_text(encoding="utf-8")
        )
    except (OSError, ValidationError) as error:
        parser.error(f"invalid profile: {error}")

    if arguments.command == "validate-profile":
        print(f"valid profile: {profile.name} ({len(profile.workloads)} workloads)")
        return

    binary = arguments.rune_binary.resolve()
    if not binary.is_file():
        parser.error(f"Rune binary does not exist: {binary}")

    try:
        artifact = run_profile(
            profile=profile,
            rune_binary=binary,
            output_path=arguments.output.resolve(),
            repository=arguments.repository.resolve(),
            build_type=arguments.build_type,
            compiler=arguments.compiler,
        )
    except BenchmarkFailedError as error:
        print(str(error), file=sys.stderr)
        raise SystemExit(1) from error

    print(f"wrote {artifact.profile} benchmark: {arguments.output.resolve()}")
    for run in artifact.runs:
        print(
            f"{run.workload.name}: "
            f"{run.search.queries_per_second:.1f} QPS, "
            f"{run.search.recall_at_k:.3f} recall@{run.workload.top_k}, "
            f"{run.resources.peak_rss_bytes / (1 << 20):.1f} MiB peak RSS"
        )


def _parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="rune-bench")
    subparsers = parser.add_subparsers(dest="command", required=True)

    validate = subparsers.add_parser("validate-profile")
    validate.add_argument("--profile", type=Path, required=True)

    run = subparsers.add_parser("run")
    run.add_argument("--profile", type=Path, required=True)
    run.add_argument("--rune-binary", type=Path, required=True)
    run.add_argument("--output", type=Path, required=True)
    run.add_argument("--repository", type=Path, default=Path.cwd())
    run.add_argument("--build-type", default="unknown")
    run.add_argument("--compiler", default=default_compiler_label())

    return parser


if __name__ == "__main__":
    main()
