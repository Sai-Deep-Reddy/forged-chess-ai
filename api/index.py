"""Vercel Python serverless entrypoint for FORGED Chess AI."""

from __future__ import annotations

import json
import sys
import urllib.parse
from http.server import BaseHTTPRequestHandler
from pathlib import Path
from typing import Any

API_DIR = Path(__file__).resolve().parent
ROOT_DIR = API_DIR.parent
if str(ROOT_DIR) not in sys.path:
    sys.path.insert(0, str(ROOT_DIR))

from web import server as srv  # noqa: E402

LINUX_ENGINE = API_DIR / "engine"
WIN_ENGINE = ROOT_DIR / "engine" / "engine.exe"
ENGINE_PATH = LINUX_ENGINE if LINUX_ENGINE.is_file() else (WIN_ENGINE if WIN_ENGINE.is_file() else LINUX_ENGINE)
NNUE_PATH = ROOT_DIR / "models" / "nnue.bin"

ENGINE_MANAGER = srv.EngineManager(engine_path=ENGINE_PATH, nnue_path=NNUE_PATH, hash_mb=32)


class handler(BaseHTTPRequestHandler):
    """Vercel serverless HTTP handler mirroring web/server.py API endpoints."""

    def log_message(self, format: str, *args: Any) -> None:
        return

    def _send_json(self, code: int, payload: dict[str, Any]) -> None:
        body = json.dumps(payload, separators=(",", ":")).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def _read_json_body(self) -> dict[str, Any]:
        raw_len = self.headers.get("Content-Length", "0")
        try:
            length = int(raw_len)
        except ValueError as exc:
            raise ValueError("Invalid Content-Length header") from exc
        if length < 0 or length > 262_144:
            raise ValueError("Request body size out of bounds")
        if length == 0:
            return {}
        raw = self.rfile.read(length)
        data = json.loads(raw.decode("utf-8"))
        if not isinstance(data, dict):
            raise ValueError("JSON body must be an object")
        return data

    def do_GET(self) -> None:
        parsed = urllib.parse.urlsplit(self.path)
        if parsed.path in ("/api/status", "/api/index.py", "/api"):
            self._send_json(200, ENGINE_MANAGER.get_status())
            return
        self._send_json(404, {"ok": False, "error": f"Unknown API endpoint: {parsed.path}"})

    def do_POST(self) -> None:
        parsed = urllib.parse.urlsplit(self.path)
        path = parsed.path
        try:
            body = self._read_json_body()
        except (ValueError, json.JSONDecodeError) as exc:
            self._send_json(400, {"ok": False, "error": str(exc)})
            return

        try:
            if path == "/api/newgame":
                evaluator = body.get("evaluator")
                res = ENGINE_MANAGER.new_game(str(evaluator) if evaluator is not None else None)
                self._send_json(200, res)
                return

            if path == "/api/position":
                fen = srv.validate_fen(body.get("fen"))
                moves = srv.validate_moves(body.get("moves"))
                evaluator = body.get("evaluator")
                quick_depth = body.get("quick_depth", 0)
                res = ENGINE_MANAGER.analyze_position(
                    fen,
                    moves,
                    str(evaluator) if evaluator is not None else None,
                    quick_depth=int(quick_depth) if quick_depth is not None else 0,
                )
                self._send_json(200, res)
                return

            if path == "/api/move":
                fen = srv.validate_fen(body.get("fen"))
                moves = srv.validate_moves(body.get("moves"))
                movetime = body.get("movetime", 600)
                depth = body.get("depth", 0)
                evaluator = body.get("evaluator")
                res = ENGINE_MANAGER.compute_move(
                    fen=fen,
                    moves=moves,
                    movetime=int(movetime) if movetime is not None else 600,
                    depth=int(depth) if depth is not None else 0,
                    evaluator=str(evaluator) if evaluator is not None else None,
                )
                self._send_json(200, res)
                return

            self._send_json(404, {"ok": False, "error": f"Unknown API endpoint: {path}"})
        except ValueError as exc:
            self._send_json(400, {"ok": False, "error": str(exc)})
        except srv.EngineError as exc:
            self._send_json(503, {"ok": False, "error": str(exc), "engine_ready": False})
        except Exception as exc:
            self._send_json(500, {"ok": False, "error": f"Internal error: {exc}"})
