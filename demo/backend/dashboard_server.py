#!/usr/bin/env python3
"""Loopback-only, read-only browser for offline five-layer run evidence."""

from __future__ import annotations

import argparse
import json
import mimetypes
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, unquote, urlsplit

ROOT = Path(__file__).resolve().parents[2]
FRONTEND = ROOT / "demo" / "frontend"
RUNS = ROOT / "demo" / "results" / "offline_demo_runs"
sys.path.insert(0, str(Path(__file__).resolve().parent))

from observability import (  # noqa: E402
    DeterministicFakeTelemetrySource,
    DisabledTelemetrySource,
    EvidenceError,
    available_run_ids,
    evidence_bundle,
    load_run,
)


class DashboardService:
    def __init__(self, runs: Path = RUNS, telemetry_source: str = "disabled") -> None:
        self.runs = runs
        if telemetry_source == "disabled":
            self.telemetry = DisabledTelemetrySource()
        elif telemetry_source == "fake":
            try:
                latest = load_run(runs)
            except EvidenceError:
                self.telemetry = DisabledTelemetrySource()
            else:
                self.telemetry = DeterministicFakeTelemetrySource(
                    latest["scenario_outputs"]["normal_processing"]["layer4"]["canonical_document"]
                )
        else:
            raise ValueError("telemetry_source must be disabled or fake")

    def get(self, target: str) -> tuple[int, str, bytes]:
        parsed = urlsplit(target)
        query = {key: values[-1] for key, values in parse_qs(parsed.query).items()}
        try:
            if parsed.path == "/api/health":
                return 200, "application/json", json.dumps({
                    "status": "ok",
                    "mode": "read_only_offline_evidence",
                    "external_connections": False,
                }).encode()
            if parsed.path == "/api/runs":
                return 200, "application/json", json.dumps({
                    "runs": available_run_ids(self.runs),
                }).encode()
            if parsed.path == "/api/runs/latest":
                run = load_run(self.runs)
                return 200, "application/json", json.dumps(
                    evidence_bundle(run, query)
                ).encode()
            if parsed.path.startswith("/api/runs/"):
                run_id = unquote(parsed.path.removeprefix("/api/runs/"))
                run = load_run(self.runs, None if run_id == "latest" else run_id)
                return 200, "application/json", json.dumps(
                    evidence_bundle(run, query)
                ).encode()
            if parsed.path == "/api/telemetry":
                return 200, "application/json", json.dumps(
                    self.telemetry.snapshot()
                ).encode()
            if parsed.path in {"/api/export/json", "/api/export/markdown"}:
                run = load_run(self.runs, query.get("run_id"))
                bundle = evidence_bundle(run, query)
                if parsed.path.endswith("json"):
                    return 200, "application/json", json.dumps(bundle, indent=2).encode()
                text = render_markdown_export(bundle)
                return 200, "text/markdown; charset=utf-8", text.encode()
        except EvidenceError as error:
            return 404, "application/json", json.dumps({"error": str(error)}).encode()
        except ValueError as error:
            return 400, "application/json", json.dumps({"error": str(error)}).encode()
        return 404, "application/json", b'{"error":"Not found"}'

    @staticmethod
    def static(path: str) -> tuple[int, str, bytes]:
        if path in {"/", "/dashboard"}:
            path = "/dashboard.html"
        target = (FRONTEND / path.lstrip("/")).resolve()
        if FRONTEND not in target.parents or not target.is_file():
            return 404, "application/json", b'{"error":"Not found"}'
        content_type = mimetypes.guess_type(target.name)[0] or "application/octet-stream"
        if content_type.startswith("text/") or content_type in {
            "application/javascript", "application/json",
        }:
            content_type += "; charset=utf-8"
        return 200, content_type, target.read_bytes()


def render_markdown_export(bundle: dict) -> str:
    summary = bundle["summary"]
    lines = [
        "# Five-Layer Run Report",
        "",
        f"- Run ID: `{bundle['run_id']}`",
        f"- Result: `{summary.get('result', 'UNKNOWN')}`",
        "- Evidence source: offline in-memory production-component run.",
        "",
        "| Layer | Status | Operation | Duration (ms) |",
        "|---|---|---|---:|",
    ]
    for event in bundle["events"]["events"]:
        lines.append(
            f"| {event['layer']} — {event['layer_name']} | {event['status']} | "
            f"{event['operation']} | {event['duration_ms'] if event['duration_ms'] is not None else 'not instrumented'} |"
        )
    lines.extend(["", "## Scenarios", ""])
    for scenario in summary.get("scenarios", []):
        lines.append(
            f"- **{scenario['scenario']}**: {scenario['result']} "
            f"(L1 {scenario['layer1']}, L2 {scenario['layer2']}, "
            f"L3 {scenario['layer3']}, L4 {scenario['layer4']}, "
            f"L5 {scenario['layer5']})"
        )
    lines.extend(["", "## Limitations", ""])
    lines.extend(f"- {item}" for item in summary.get("evidence_limitations", []))
    return "\n".join(lines) + "\n"


class Handler(BaseHTTPRequestHandler):
    service = DashboardService()

    def do_GET(self) -> None:  # noqa: N802
        if self.path.startswith("/api/"):
            status, content_type, body = self.service.get(self.path)
        else:
            status, content_type, body = self.service.static(urlsplit(self.path).path)
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self) -> None:  # noqa: N802
        self.send_error(405, "Read-only dashboard")

    def do_PUT(self) -> None:  # noqa: N802
        self.send_error(405, "Read-only dashboard")

    def do_DELETE(self) -> None:  # noqa: N802
        self.send_error(405, "Read-only dashboard")

    def log_message(self, _format: str, *args) -> None:
        return


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8010)
    parser.add_argument(
        "--telemetry-source",
        choices=("disabled", "fake"),
        default="disabled",
        help="Live sources are not implemented; fake is a deterministic UI/test fixture.",
    )
    args = parser.parse_args()
    Handler.service = DashboardService(telemetry_source=args.telemetry_source)
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print(f"Read-only demo dashboard: http://127.0.0.1:{args.port}/", flush=True)
    print(f"Telemetry source: {args.telemetry_source}; external connections disabled.", flush=True)
    try:
        server.serve_forever()
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
