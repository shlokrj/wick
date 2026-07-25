from __future__ import annotations

import socket

from rune_bench.process import reserve_local_port


def test_reserved_local_port_is_bindable() -> None:
    port = reserve_local_port()
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
        listener.bind(("127.0.0.1", port))
