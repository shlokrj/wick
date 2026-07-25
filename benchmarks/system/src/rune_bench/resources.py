from __future__ import annotations

import statistics
import threading
from pathlib import Path

import psutil


class RssSampler:
    def __init__(self, pid: int, interval_ms: int) -> None:
        self._process = psutil.Process(pid)
        self._interval_seconds = interval_ms / 1000.0
        self._samples: list[int] = []
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None

    def start(self) -> None:
        if self._thread is not None:
            raise RuntimeError("RSS sampler is already running")
        self._sample()
        self._thread = threading.Thread(target=self._run, name="rune-rss-sampler", daemon=True)
        self._thread.start()

    def stop(self) -> tuple[int, int]:
        self._stop.set()
        if self._thread is not None:
            self._thread.join(timeout=2.0)
        self._sample()
        if not self._samples:
            return 0, 0
        steady_window = self._samples[max(0, len(self._samples) // 2) :]
        return max(self._samples), int(statistics.median(steady_window))

    def _run(self) -> None:
        while not self._stop.wait(self._interval_seconds):
            self._sample()

    def _sample(self) -> None:
        try:
            self._samples.append(self._process.memory_info().rss)
        except (psutil.NoSuchProcess, psutil.AccessDenied):
            return


def allocated_directory_bytes(path: Path) -> int:
    total = 0
    for item in path.rglob("*"):
        if not item.is_file():
            continue
        stat = item.stat()
        blocks = getattr(stat, "st_blocks", 0)
        total += blocks * 512 if blocks else stat.st_size
    return total
