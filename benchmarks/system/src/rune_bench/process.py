from __future__ import annotations

import socket
import subprocess
import time
from pathlib import Path
from types import TracebackType
from typing import BinaryIO

from rune_client import RuneClient, RuneError


class RuneProcess:
    def __init__(
        self,
        *,
        binary: Path,
        data_directory: Path,
        port: int,
        startup_timeout_seconds: float,
    ) -> None:
        self.binary = binary
        self.data_directory = data_directory
        self.port = port
        self.startup_timeout_seconds = startup_timeout_seconds
        self.log_path = data_directory.parent / f"{data_directory.name}.log"
        self._process: subprocess.Popen[bytes] | None = None
        self._log: BinaryIO | None = None

    @property
    def base_url(self) -> str:
        return f"http://127.0.0.1:{self.port}"

    @property
    def pid(self) -> int:
        if self._process is None or self._process.poll() is not None:
            raise RuntimeError("Rune is not running")
        return self._process.pid

    def start(self) -> tuple[float, str]:
        if self._process is not None and self._process.poll() is None:
            raise RuntimeError("Rune is already running")

        self.data_directory.mkdir(parents=True, exist_ok=True)
        self._close_log()
        self._log = self.log_path.open("ab")
        started = time.perf_counter()
        self._process = subprocess.Popen(
            [
                str(self.binary),
                "serve",
                "--host",
                "127.0.0.1",
                "--port",
                str(self.port),
                "--data-dir",
                str(self.data_directory),
            ],
            stdin=subprocess.DEVNULL,
            stdout=self._log,
            stderr=subprocess.STDOUT,
        )

        deadline = started + self.startup_timeout_seconds
        last_error = ""
        while time.perf_counter() < deadline:
            if self._process.poll() is not None:
                raise RuntimeError(
                    f"Rune exited with code {self._process.returncode}: {self._log_tail()}"
                )
            try:
                with RuneClient(self.base_url, timeout=0.25) as client:
                    health = client.health()
                return (time.perf_counter() - started) * 1000.0, health.version
            except RuneError as error:
                last_error = str(error)
                time.sleep(0.02)

        self.crash()
        raise TimeoutError(f"Rune did not become healthy: {last_error}")

    def stop(self, *, timeout_seconds: float = 15.0) -> None:
        process = self._process
        if process is None:
            self._close_log()
            return
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=timeout_seconds)
            except subprocess.TimeoutExpired as error:
                process.kill()
                process.wait(timeout=5.0)
                raise TimeoutError("Rune did not stop after SIGTERM") from error
        if process.returncode != 0:
            raise RuntimeError(f"Rune stopped with code {process.returncode}: {self._log_tail()}")
        self._process = None
        self._close_log()

    def crash(self) -> None:
        process = self._process
        if process is not None and process.poll() is None:
            process.kill()
            process.wait(timeout=5.0)
        self._process = None
        self._close_log()

    def close(self) -> None:
        if self._process is not None and self._process.poll() is None:
            self.stop()
        else:
            self._process = None
            self._close_log()

    def __enter__(self) -> RuneProcess:
        return self

    def __exit__(
        self,
        exception_type: type[BaseException] | None,
        exception: BaseException | None,
        traceback: TracebackType | None,
    ) -> None:
        del exception, traceback
        if exception_type is None:
            self.close()
        else:
            self.crash()

    def _close_log(self) -> None:
        if self._log is not None:
            self._log.close()
            self._log = None

    def _log_tail(self) -> str:
        if self._log is not None:
            self._log.flush()
        if not self.log_path.exists():
            return "no server log"
        contents = self.log_path.read_text(encoding="utf-8", errors="replace")
        return contents[-2000:].strip()


def reserve_local_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
        listener.bind(("127.0.0.1", 0))
        port = listener.getsockname()[1]
    return int(port)
