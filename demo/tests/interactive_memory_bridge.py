#!/usr/bin/env python3
"""Invoke the real console request handler through in-memory streams only."""

from __future__ import annotations

import io
import json
import os
import sys
from email.message import Message
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
os.environ["MISSION_CONSOLE_ENABLE_TEST_HOOKS"] = "1"
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "demo"))

from backend import server  # noqa: E402


class MemoryHandler(server.Handler):
    def __init__(self, request: dict[str, Any]) -> None:
        self.path = request["path"]
        self.command = request["method"]
        self.headers = Message()
        body = json.dumps(request.get("body", {})).encode("utf-8")
        self.headers["Content-Length"] = str(len(body))
        self.rfile = io.BytesIO(body)
        self.wfile = io.BytesIO()
        self.status = 200
        self.response_headers: dict[str, str] = {}

    def send_response(self, code: int, message: str | None = None) -> None:
        self.status = code

    def send_header(self, keyword: str, value: str) -> None:
        self.response_headers[keyword] = value

    def end_headers(self) -> None:
        return


def main() -> None:
    request = json.loads(sys.stdin.read())
    handler = MemoryHandler(request)
    if request["method"] == "POST":
        handler.do_POST()
    elif request["method"] == "GET":
        handler.do_GET()
    else:
        raise ValueError("Only GET and POST are supported by the in-memory bridge")
    response = handler.wfile.getvalue()
    try:
        payload = json.loads(response)
    except json.JSONDecodeError:
        payload = response.decode("utf-8")
    print(json.dumps({"status": handler.status, "payload": payload}))


if __name__ == "__main__":
    main()
