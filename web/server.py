#!/usr/bin/env python3
"""Local HTTP server bridging the FORGED Chess AI web UI to engine/engine.exe."""

from __future__ import annotations

import argparse
import csv
import datetime as dt
import http.server
import json
import mimetypes
import os
import re
import signal
import subprocess
import sys
import threading
import time
import urllib.parse
from pathlib import Path
from typing import Any, Optional

WEB_DIR = Path(__file__).resolve().parent
ROOT_DIR = WEB_DIR.parent
DEFAULT_ENGINE_PATH = ROOT_DIR / "engine" / "engine.exe"
DEFAULT_NNUE_PATH = ROOT_DIR / "models" / "nnue.bin"
TRAIN_LOG_PATH = ROOT_DIR / "models" / "train_log.csv"
DATA_STATS_PATH = ROOT_DIR / "data" / "stats.json"
EXPECTED_NNUE_BYTES = 789_540
STARTPOS_FEN = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"

UCI_MOVE_RE = re.compile(r"^[a-h][1-8][a-h][1-8][qrbn]?$")
FEN_RE = re.compile(r"^[1-8pnbrqkPNBRQK/]+ [wb] (-|[KQkq]{1,4}) (-|[a-h][36]) \d+ \d+$")
VALID_STATUSES = {
    "playing",
    "checkmate",
    "stalemate",
    "draw_50",
    "draw_rep",
    "draw_material",
}


def validate_moves(raw_moves: Any) -> list[str]:
    if raw_moves is None:
        return []
    if not isinstance(raw_moves, list):
        raise ValueError("'moves' must be a list of UCI move strings")
    cleaned: list[str] = []
    for mv in raw_moves:
        if not isinstance(mv, str):
            raise ValueError("Each move must be a string")
        m = mv.strip().lower()
        if not UCI_MOVE_RE.match(m):
            raise ValueError(f"Invalid UCI move: {mv!r}")
        cleaned.append(m)
    if len(cleaned) > 1000:
        raise ValueError("Move list exceeds maximum allowed length")
    return cleaned


def validate_fen(raw_fen: Any) -> Optional[str]:
    if raw_fen is None or raw_fen == "" or raw_fen == "startpos":
        return None
    if not isinstance(raw_fen, str):
        raise ValueError("'fen' must be a string")
    fen = " ".join(raw_fen.strip().split())
    if not FEN_RE.match(fen):
        raise ValueError(f"Invalid FEN string: {raw_fen!r}")
    return fen


def is_in_check_from_fen(fen: str) -> bool:
    """Lightweight pure-Python check detector for UI ember highlight."""
    parts = fen.split()
    if len(parts) < 2:
        return False
    board_str, stm = parts[0], parts[1]
    ranks = board_str.split("/")
    if len(ranks) != 8:
        return False

    grid: list[list[str]] = []
    king_char = "K" if stm == "w" else "k"
    kr = kc = -1
    for r_idx, row in enumerate(ranks):
        rank_cells: list[str] = []
        for ch in row:
            if ch.isdigit():
                rank_cells.extend([""] * int(ch))
            else:
                if ch == king_char:
                    kr, kc = r_idx, len(rank_cells)
                rank_cells.append(ch)
        if len(rank_cells) != 8:
            return False
        grid.append(rank_cells)

    if kr < 0:
        return False

    attacker_white = stm == "b"

    def is_enemy(piece: str, kind: str) -> bool:
        if not piece:
            return False
        if piece.isupper() != attacker_white:
            return False
        return piece.lower() == kind

    def inside(r: int, c: int) -> bool:
        return 0 <= r < 8 and 0 <= c < 8

    # Pawn attacks (grid row 0 is rank 8)
    pawn_row = kr + 1 if attacker_white else kr - 1
    for dc in (-1, 1):
        pc = kc + dc
        if inside(pawn_row, pc) and is_enemy(grid[pawn_row][pc], "p"):
            return True

    # Knight attacks
    for dr, dc in ((-2, -1), (-2, 1), (-1, -2), (-1, 2), (1, -2), (1, 2), (2, -1), (2, 1)):
        nr, nc = kr + dr, kc + dc
        if inside(nr, nc) and is_enemy(grid[nr][nc], "n"):
            return True

    # King attacks
    for dr in (-1, 0, 1):
        for dc in (-1, 0, 1):
            if dr == 0 and dc == 0:
                continue
            nr, nc = kr + dr, kc + dc
            if inside(nr, nc) and is_enemy(grid[nr][nc], "k"):
                return True

    # Orthogonal rays (rook/queen)
    for dr, dc in ((-1, 0), (1, 0), (0, -1), (0, 1)):
        nr, nc = kr + dr, kc + dc
        while inside(nr, nc):
            sq = grid[nr][nc]
            if sq:
                if sq.isupper() == attacker_white and sq.lower() in ("r", "q"):
                    return True
                break
            nr += dr
            nc += dc

    # Diagonal rays (bishop/queen)
    for dr, dc in ((-1, -1), (-1, 1), (1, -1), (1, 1)):
        nr, nc = kr + dr, kc + dc
        while inside(nr, nc):
            sq = grid[nr][nc]
            if sq:
                if sq.isupper() == attacker_white and sq.lower() in ("b", "q"):
                    return True
                break
            nr += dr
            nc += dc

    return False


def read_model_stats() -> Optional[dict[str, Any]]:
    if not TRAIN_LOG_PATH.is_file():
        return None
    try:
        rows: list[dict[str, str]] = []
        with TRAIN_LOG_PATH.open("r", encoding="utf-8", errors="replace", newline="") as f:
            reader = csv.DictReader(f)
            for row in reader:
                if row:
                    rows.append({k.strip().lower(): (v.strip() if v else "") for k, v in row.items() if k})
        if not rows:
            return None

        def parse_float(val: str) -> Optional[float]:
            try:
                return float(val)
            except (TypeError, ValueError):
                return None

        last = rows[-1]
        best_row = None
        best_val = None
        for row in rows:
            v = parse_float(row.get("val_loss") or row.get("val") or "")
            if v is not None and (best_val is None or v < best_val):
                best_val = v
                best_row = row

        return {
            "epochs_logged": len(rows),
            "last_epoch": last.get("epoch"),
            "train_loss": parse_float(last.get("train_loss") or last.get("train") or ""),
            "val_loss": parse_float(last.get("val_loss") or last.get("val") or ""),
            "best_val_loss": best_val,
            "best_epoch": best_row.get("epoch") if best_row else None,
            "raw_last": last,
        }
    except OSError:
        return None


def read_data_stats() -> Optional[dict[str, Any]]:
    if not DATA_STATS_PATH.is_file():
        return None
    try:
        with DATA_STATS_PATH.open("r", encoding="utf-8", errors="replace") as f:
            data = json.load(f)
        if not isinstance(data, dict):
            return None
        return data
    except (OSError, json.JSONDecodeError):
        return None


def get_nnue_info(nnue_path: Path) -> dict[str, Any]:
    if not nnue_path.is_file():
        return {
            "exists": False,
            "path": str(nnue_path),
            "size_bytes": 0,
            "mtime": None,
            "mtime_ns": 0,
            "valid_size": False,
            "expected_bytes": EXPECTED_NNUE_BYTES,
        }
    try:
        st = nnue_path.stat()
        mtime_iso = dt.datetime.fromtimestamp(st.st_mtime, tz=dt.timezone.utc).isoformat()
        return {
            "exists": True,
            "path": str(nnue_path),
            "size_bytes": st.st_size,
            "mtime": mtime_iso,
            "mtime_ns": st.st_mtime_ns,
            "valid_size": st.st_size == EXPECTED_NNUE_BYTES,
            "expected_bytes": EXPECTED_NNUE_BYTES,
        }
    except OSError:
        return {
            "exists": False,
            "path": str(nnue_path),
            "size_bytes": 0,
            "mtime": None,
            "mtime_ns": 0,
            "valid_size": False,
            "expected_bytes": EXPECTED_NNUE_BYTES,
        }


def parse_legal_lines(lines: list[str]) -> tuple[list[str], str]:
    moves: list[str] = []
    status = "playing"
    for line in lines:
        s = line.strip()
        if not s:
            continue
        low = s.lower()
        if "status:" in low:
            idx = low.index("status:")
            before = s[:idx].strip()
            after = s[idx + len("status:") :].strip().split()[0].lower() if s[idx + len("status:") :].strip() else ""
            if before:
                for tok in before.replace("legal:", "").replace("Legal:", "").split():
                    t = tok.strip().lower()
                    if t != "none" and UCI_MOVE_RE.match(t):
                        moves.append(t)
            if after in VALID_STATUSES:
                status = after
            continue
        # Otherwise scan tokens for legal UCI moves
        cleaned = s
        if low.startswith("legal:"):
            cleaned = s[6:]
        for tok in cleaned.split():
            t = tok.strip().lower()
            if t != "none" and UCI_MOVE_RE.match(t):
                moves.append(t)
    # Deduplicate while preserving order
    seen: set[str] = set()
    uniq: list[str] = []
    for m in moves:
        if m not in seen:
            seen.add(m)
            uniq.append(m)
    return uniq, status


def parse_eval_lines(lines: list[str]) -> tuple[Optional[int], Optional[str]]:
    score_cp: Optional[int] = None
    evaluator: Optional[str] = None
    for line in lines:
        s = line.strip()
        if not s:
            continue
        low = s.lower()
        if "nnue" in low:
            evaluator = "NNUE"
        elif "pesto" in low:
            evaluator = "PeSTO"
        m = re.search(r"([+-]?\d+)\s*cp\b", s, flags=re.IGNORECASE)
        if m:
            score_cp = int(m.group(1))
            continue
        m = re.search(r"eval[^0-9+-]*([+-]?\d+)", s, flags=re.IGNORECASE)
        if m:
            score_cp = int(m.group(1))
            continue
        if score_cp is None and re.fullmatch(r"[+-]?\d+", s):
            score_cp = int(s)
    return score_cp, evaluator


def parse_fen_from_d(lines: list[str]) -> Optional[str]:
    for line in lines:
        s = line.strip()
        if s.lower().startswith("fen:"):
            cand = " ".join(s[4:].strip().split())
            if FEN_RE.match(cand):
                return cand
        m = re.search(r"([1-8pnbrqkPNBRQK/]+ [wb] (?:-|[KQkq]{1,4}) (?:-|[a-h][36]) \d+ \d+)", s)
        if m:
            return m.group(1)
    return None


def compute_stm_fallback(fen: Optional[str], moves: list[str]) -> str:
    base = fen or STARTPOS_FEN
    parts = base.split()
    stm = parts[1] if len(parts) >= 2 and parts[1] in ("w", "b") else "w"
    if len(moves) % 2 == 1:
        return "b" if stm == "w" else "w"
    return stm


class EngineError(RuntimeError):
    """Raised when engine.exe is missing, unresponsive, or errors."""


class EngineManager:
    """Thread-safe UCI subprocess manager for engine/engine.exe."""

    def __init__(self, engine_path: Path, nnue_path: Path, hash_mb: int = 64) -> None:
        self.engine_path = engine_path
        self.nnue_path = nnue_path
        self.hash_mb = max(1, min(512, hash_mb))
        self.lock = threading.Lock()
        self.proc: Optional[subprocess.Popen[str]] = None
        self.engine_name = "FORGED Chess Engine"
        self.options: set[str] = set()
        self.active_evaluator = "PeSTO"
        self.nnue_loaded = False
        self._engine_mtime_ns = 0
        self._nnue_mtime_ns = 0
        self._last_error: Optional[str] = None
        self._stderr_lines: list[str] = []

    def _drain_stderr(self, proc: subprocess.Popen[str]) -> None:
        if proc.stderr is None:
            return
        try:
            for line in proc.stderr:
                line = line.strip()
                if line:
                    self._stderr_lines.append(line)
                    if len(self._stderr_lines) > 20:
                        self._stderr_lines.pop(0)
        except Exception:
            pass

    def _stop_locked(self) -> None:
        proc = self.proc
        self.proc = None
        self.nnue_loaded = False
        if proc is None:
            return
        try:
            if proc.poll() is None and proc.stdin is not None:
                proc.stdin.write("quit\n")
                proc.stdin.flush()
                proc.wait(timeout=1.5)
        except Exception:
            try:
                if proc.poll() is None:
                    proc.kill()
                proc.wait(timeout=1.5)
            except Exception:
                pass
        finally:
            for stream in (proc.stdin, proc.stdout, proc.stderr):
                if stream is not None:
                    try:
                        stream.close()
                    except Exception:
                        pass

    def stop(self) -> None:
        with self.lock:
            self._stop_locked()

    def _send_locked(self, cmd: str) -> None:
        if self.proc is None or self.proc.stdin is None or self.proc.poll() is not None:
            raise EngineError("Engine process is not running")
        try:
            self.proc.stdin.write(cmd + "\n")
            self.proc.stdin.flush()
        except OSError as exc:
            self._last_error = f"Failed writing to engine stdin: {exc}"
            self._stop_locked()
            raise EngineError(self._last_error) from exc

    def _read_until_locked(self, predicate, timeout: float = 10.0) -> list[str]:
        if self.proc is None or self.proc.stdout is None:
            raise EngineError("Engine process is not running")
        lines: list[str] = []
        deadline = time.monotonic() + timeout
        result_box: dict[str, Any] = {}

        while time.monotonic() < deadline:
            remaining = max(0.05, deadline - time.monotonic())
            done = threading.Event()

            def reader() -> None:
                try:
                    result_box["line"] = self.proc.stdout.readline()  # type: ignore[union-attr]
                except Exception as exc:
                    result_box["err"] = exc
                finally:
                    done.set()

            t = threading.Thread(target=reader, daemon=True)
            t.start()
            if not done.wait(timeout=min(remaining, 15.0)):
                # Attempt graceful stop if engine hung on search
                try:
                    if self.proc and self.proc.stdin:
                        self.proc.stdin.write("stop\n")
                        self.proc.stdin.flush()
                except Exception:
                    pass
                self._stop_locked()
                raise EngineError(f"Engine timed out after {timeout:.1f}s waiting for response")
            if "err" in result_box:
                self._stop_locked()
                raise EngineError(f"Engine stdout error: {result_box['err']}")
            raw = result_box.pop("line", "")
            if raw == "":
                exit_code = self.proc.poll() if self.proc else None
                stderr_hint = f" ({self._stderr_lines[-1]})" if self._stderr_lines else ""
                self._stop_locked()
                raise EngineError(f"Engine exited unexpectedly (code={exit_code}){stderr_hint}")
            line = raw.strip()
            lines.append(line)
            if predicate(line):
                return lines

        self._stop_locked()
        raise EngineError(f"Engine timed out after {timeout:.1f}s")

    def _sync_ready_locked(self, timeout: float = 6.0) -> list[str]:
        self._send_locked("isready")
        lines = self._read_until_locked(lambda ln: ln == "readyok", timeout=timeout)
        return [ln for ln in lines if ln != "readyok"]

    def _ensure_started_locked(self) -> None:
        if not self.engine_path.is_file():
            self._stop_locked()
            self._last_error = f"Engine binary not found at {self.engine_path}"
            raise EngineError(self._last_error)

        cur_engine_mtime = self.engine_path.stat().st_mtime_ns
        nnue_info = get_nnue_info(self.nnue_path)
        nnue_usable = nnue_info["exists"] and nnue_info["valid_size"]

        # Restart if binary was rebuilt or process died
        if self.proc is not None and (
            self.proc.poll() is not None or cur_engine_mtime != self._engine_mtime_ns
        ):
            self._stop_locked()

        if self.proc is None:
            creationflags = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0
            try:
                proc = subprocess.Popen(
                    [str(self.engine_path)],
                    stdin=subprocess.PIPE,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    text=True,
                    encoding="utf-8",
                    errors="replace",
                    bufsize=1,
                    cwd=str(ROOT_DIR),
                    creationflags=creationflags,
                )
            except OSError as exc:
                self._last_error = f"Failed to launch engine: {exc}"
                raise EngineError(self._last_error) from exc

            self.proc = proc
            self._engine_mtime_ns = cur_engine_mtime
            self._stderr_lines.clear()
            self.options.clear()
            self.nnue_loaded = False
            self._nnue_mtime_ns = 0
            threading.Thread(target=self._drain_stderr, args=(proc,), daemon=True).start()

            self._send_locked("uci")
            uci_lines = self._read_until_locked(lambda ln: ln == "uciok", timeout=6.0)
            for ln in uci_lines:
                if ln.startswith("id name "):
                    self.engine_name = ln[len("id name ") :].strip()
                elif ln.startswith("option name "):
                    m = re.match(r"option name (.+?) type\b", ln)
                    if m:
                        self.options.add(m.group(1).strip().lower())

            if "hash" in self.options:
                self._send_locked(f"setoption name Hash value {self.hash_mb}")

            self._sync_ready_locked()
            self._configure_nnue_locked(nnue_info)
            self._last_error = None
        else:
            # Hot-reload NNUE weights if nnue.bin appeared or was updated during training
            if nnue_info["mtime_ns"] != self._nnue_mtime_ns:
                self._configure_nnue_locked(nnue_info)
            elif nnue_usable and not self.nnue_loaded:
                self._configure_nnue_locked(nnue_info)

    def _configure_nnue_locked(self, nnue_info: dict[str, Any]) -> None:
        usable = nnue_info["exists"] and nnue_info["valid_size"]
        if usable and "evalfile" in self.options:
            self._send_locked(f"setoption name EvalFile value {self.nnue_path}")
            self._sync_ready_locked()
            self.nnue_loaded = True
            self._nnue_mtime_ns = nnue_info["mtime_ns"]
            self._set_evaluator_locked("nnue")
        else:
            self.nnue_loaded = False
            self._nnue_mtime_ns = nnue_info["mtime_ns"]
            self._set_evaluator_locked("pesto")

    def _set_evaluator_locked(self, requested: Optional[str]) -> tuple[str, bool, Optional[str]]:
        """Switch active evaluator. Returns (actual_name, fallback_used, fallback_reason)."""
        nnue_info = get_nnue_info(self.nnue_path)
        nnue_usable = nnue_info["exists"] and nnue_info["valid_size"]

        want = (requested or ("nnue" if nnue_usable else "pesto")).strip().lower()
        if want not in ("nnue", "pesto"):
            want = "nnue" if nnue_usable else "pesto"

        fallback_used = False
        fallback_reason: Optional[str] = None

        if want == "nnue" and not nnue_usable:
            want = "pesto"
            fallback_used = True
            if not nnue_info["exists"]:
                fallback_reason = "models/nnue.bin is not trained yet — using PeSTO baseline."
            else:
                fallback_reason = (
                    f"models/nnue.bin size ({nnue_info['size_bytes']} B) does not match "
                    f"expected {EXPECTED_NNUE_BYTES} B — using PeSTO baseline."
                )

        if "usennue" in self.options:
            self._send_locked(f"setoption name UseNNUE value {'true' if want == 'nnue' else 'false'}")
            self._sync_ready_locked()

        self.active_evaluator = "NNUE" if want == "nnue" else "PeSTO"
        return self.active_evaluator, fallback_used, fallback_reason

    def _set_position_locked(self, fen: Optional[str], moves: list[str]) -> None:
        if fen:
            cmd = f"position fen {fen}"
        else:
            cmd = "position startpos"
        if moves:
            cmd += " moves " + " ".join(moves)
        self._send_locked(cmd)

    def _inspect_position_locked(self, fen: Optional[str], moves: list[str]) -> dict[str, Any]:
        self._set_position_locked(fen, moves)

        self._send_locked("d")
        d_lines = self._sync_ready_locked()
        exact_fen = parse_fen_from_d(d_lines) or (fen if fen and not moves else None)
        stm = (
            exact_fen.split()[1]
            if exact_fen and len(exact_fen.split()) >= 2
            else compute_stm_fallback(fen, moves)
        )

        self._send_locked("legal")
        legal_lines = self._sync_ready_locked()
        legal_moves, status = parse_legal_lines(legal_lines)

        self._send_locked("eval")
        eval_lines = self._sync_ready_locked()
        stm_eval_cp, eval_name = parse_eval_lines(eval_lines)

        # Convert side-to-move static eval to White's perspective
        eval_white_cp: Optional[int] = None
        if stm_eval_cp is not None:
            eval_white_cp = stm_eval_cp if stm == "w" else -stm_eval_cp

        # Infer terminal status cleanly if engine returned none with no status line
        if not legal_moves and status == "playing":
            if exact_fen and is_in_check_from_fen(exact_fen):
                status = "checkmate"
            else:
                status = "stalemate"

        in_check = bool(exact_fen and is_in_check_from_fen(exact_fen))
        if eval_name:
            self.active_evaluator = eval_name

        return {
            "fen": exact_fen,
            "stm": stm,
            "legal_moves": legal_moves,
            "status": status,
            "eval_cp": eval_white_cp,
            "eval_evaluator": eval_name or self.active_evaluator,
            "in_check": in_check,
        }

    def get_status(self) -> dict[str, Any]:
        nnue_info = get_nnue_info(self.nnue_path)
        model_stats = read_model_stats()
        data_stats = read_data_stats()
        engine_exists = self.engine_path.is_file()
        engine_ready = False
        engine_error = self._last_error

        if engine_exists:
            with self.lock:
                try:
                    self._ensure_started_locked()
                    engine_ready = True
                    engine_error = None
                except EngineError as exc:
                    engine_ready = False
                    engine_error = str(exc)
        else:
            engine_error = f"Waiting for engine binary ({self.engine_path.name})."

        return {
            "ok": True,
            "engine_exists": engine_exists,
            "engine_ready": engine_ready,
            "engine_error": engine_error,
            "engine_name": self.engine_name,
            "active_evaluator": self.active_evaluator,
            "nnue_available": nnue_info["exists"] and nnue_info["valid_size"],
            "nnue_exists": nnue_info["exists"],
            "nnue_path": str(self.nnue_path),
            "nnue_size_bytes": nnue_info["size_bytes"],
            "nnue_expected_bytes": EXPECTED_NNUE_BYTES,
            "nnue_mtime": nnue_info["mtime"],
            "model_stats": model_stats,
            "data_stats": data_stats,
        }

    def new_game(self, evaluator: Optional[str] = None) -> dict[str, Any]:
        with self.lock:
            self._ensure_started_locked()
            actual_eval, fallback_used, fallback_reason = self._set_evaluator_locked(evaluator)
            self._send_locked("ucinewgame")
            self._sync_ready_locked()
            pos = self._inspect_position_locked(None, [])
            return {
                "ok": True,
                "evaluator": actual_eval,
                "fallback_used": fallback_used,
                "fallback_reason": fallback_reason,
                **pos,
            }

    def analyze_position(
        self,
        fen: Optional[str],
        moves: list[str],
        evaluator: Optional[str] = None,
        quick_depth: int = 0,
    ) -> dict[str, Any]:
        quick_depth = max(0, min(8, int(quick_depth or 0)))
        with self.lock:
            self._ensure_started_locked()
            actual_eval, fallback_used, fallback_reason = (
                self._set_evaluator_locked(evaluator)
                if evaluator is not None
                else (self.active_evaluator, False, None)
            )
            info = self._inspect_position_locked(fen, moves)
            mate_white: Optional[int] = None
            if quick_depth > 0 and info["status"] == "playing" and info["legal_moves"]:
                self._set_position_locked(fen, moves)
                self._send_locked(f"go depth {quick_depth}")
                lines = self._read_until_locked(
                    lambda ln: ln.startswith("bestmove "), timeout=6.0
                )
                q_cp: Optional[int] = None
                q_mate: Optional[int] = None
                for ln in lines:
                    if ln.startswith("info "):
                        m_cp = re.search(r"\bscore\s+cp\s+(-?\d+)", ln)
                        if m_cp:
                            q_cp = int(m_cp.group(1))
                            q_mate = None
                        m_mate = re.search(r"\bscore\s+mate\s+(-?\d+)", ln)
                        if m_mate:
                            q_mate = int(m_mate.group(1))
                            q_cp = None
                if info["stm"] == "b":
                    if q_cp is not None:
                        q_cp = -q_cp
                    if q_mate is not None:
                        q_mate = -q_mate
                if q_cp is not None:
                    info["eval_cp"] = q_cp
                elif q_mate is not None:
                    info["eval_cp"] = None
                    mate_white = q_mate
            return {
                "ok": True,
                "evaluator": info["eval_evaluator"] or actual_eval,
                "mate": mate_white,
                "fallback_used": fallback_used,
                "fallback_reason": fallback_reason,
                **info,
            }

    def compute_move(
        self,
        fen: Optional[str],
        moves: list[str],
        movetime: int = 600,
        depth: int = 0,
        evaluator: Optional[str] = None,
    ) -> dict[str, Any]:
        movetime = max(50, min(15_000, int(movetime or 0))) if depth <= 0 else max(0, min(15_000, int(movetime or 0)))
        depth = max(0, min(20, int(depth or 0)))

        with self.lock:
            self._ensure_started_locked()
            actual_eval, fallback_used, fallback_reason = self._set_evaluator_locked(evaluator)

            # Check current side-to-move and terminal state first
            before = self._inspect_position_locked(fen, moves)
            stm_before = before["stm"]
            if before["status"] != "playing" or not before["legal_moves"]:
                return {
                    "ok": True,
                    "bestmove": None,
                    "score_cp": before["eval_cp"],
                    "mate": None,
                    "depth": 0,
                    "nodes": 0,
                    "nps": 0,
                    "time_ms": 0,
                    "pv": [],
                    "evaluator": actual_eval,
                    "requested_evaluator": (evaluator or actual_eval).upper(),
                    "fallback_used": fallback_used,
                    "fallback_reason": fallback_reason,
                    "legal_after": before["legal_moves"],
                    "status_after": before["status"],
                    "fen_after": before["fen"],
                    "stm_after": before["stm"],
                    "eval_after_cp": before["eval_cp"],
                    "in_check_after": before["in_check"],
                }

            self._set_position_locked(fen, moves)
            if depth > 0:
                go_cmd = f"go depth {depth}"
            else:
                go_cmd = f"go movetime {movetime}"

            t0 = time.monotonic()
            self._send_locked(go_cmd)
            search_timeout = max(10.0, (movetime / 1000.0) + 12.0 if depth <= 0 else 45.0)
            lines = self._read_until_locked(lambda ln: ln.startswith("bestmove "), timeout=search_timeout)
            elapsed_ms = int((time.monotonic() - t0) * 1000)

            bestmove: Optional[str] = None
            last_info: dict[str, Any] = {
                "depth": 0,
                "score_cp": None,
                "mate": None,
                "nodes": 0,
                "nps": 0,
                "time_ms": elapsed_ms,
                "pv": [],
            }

            for ln in lines:
                if ln.startswith("info "):
                    m_depth = re.search(r"\bdepth\s+(\d+)", ln)
                    if m_depth:
                        last_info["depth"] = int(m_depth.group(1))
                    m_cp = re.search(r"\bscore\s+cp\s+(-?\d+)", ln)
                    if m_cp:
                        last_info["score_cp"] = int(m_cp.group(1))
                        last_info["mate"] = None
                    m_mate = re.search(r"\bscore\s+mate\s+(-?\d+)", ln)
                    if m_mate:
                        last_info["mate"] = int(m_mate.group(1))
                        last_info["score_cp"] = None
                    m_nodes = re.search(r"\bnodes\s+(\d+)", ln)
                    if m_nodes:
                        last_info["nodes"] = int(m_nodes.group(1))
                    m_nps = re.search(r"\bnps\s+(\d+)", ln)
                    if m_nps:
                        last_info["nps"] = int(m_nps.group(1))
                    m_time = re.search(r"\btime\s+(\d+)", ln)
                    if m_time:
                        last_info["time_ms"] = int(m_time.group(1))
                    m_pv = re.search(r"\bpv\s+(.+)$", ln)
                    if m_pv:
                        last_info["pv"] = [
                            tok for tok in m_pv.group(1).strip().split() if UCI_MOVE_RE.match(tok.lower())
                        ]
                elif ln.startswith("bestmove "):
                    parts = ln.split()
                    if len(parts) >= 2 and parts[1].lower() not in ("(none)", "none", "0000"):
                        bestmove = parts[1].lower()

            # Convert UCI side-to-move search score to White's perspective
            score_cp_white = last_info["score_cp"]
            mate_white = last_info["mate"]
            if stm_before == "b":
                if score_cp_white is not None:
                    score_cp_white = -score_cp_white
                if mate_white is not None:
                    mate_white = -mate_white

            if bestmove:
                after = self._inspect_position_locked(fen, moves + [bestmove])
            else:
                after = before

            return {
                "ok": True,
                "bestmove": bestmove,
                "score_cp": score_cp_white,
                "mate": mate_white,
                "depth": last_info["depth"],
                "nodes": last_info["nodes"],
                "nps": last_info["nps"],
                "time_ms": last_info["time_ms"] if last_info["time_ms"] > 0 else elapsed_ms,
                "pv": last_info["pv"],
                "evaluator": actual_eval,
                "requested_evaluator": (evaluator or actual_eval).upper(),
                "fallback_used": fallback_used,
                "fallback_reason": fallback_reason,
                "legal_after": after["legal_moves"],
                "status_after": after["status"],
                "fen_after": after["fen"],
                "stm_after": after["stm"],
                "eval_after_cp": after["eval_cp"],
                "in_check_after": after["in_check"],
            }


ENGINE_MANAGER: Optional[EngineManager] = None


class ChessHTTPHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, format: str, *args: Any) -> None:
        # Suppress noisy static polling logs; log API errors or server startup only
        msg = format % args
        if " /api/status " in msg and " 200 " in msg:
            return
        sys.stdout.write(f"[web] {self.address_string()} {msg}\n")
        sys.stdout.flush()

    def _send_bytes(self, code: int, body: bytes, content_type: str, cache_control: str) -> None:
        self.send_response(code)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", cache_control)
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def _send_json(self, code: int, payload: dict[str, Any]) -> None:
        body = json.dumps(payload, separators=(",", ":")).encode("utf-8")
        self._send_bytes(code, body, "application/json; charset=utf-8", "no-store")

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

    def _serve_static(self, rel_path: str) -> None:
        if rel_path == "" or rel_path == "/":
            rel_path = "/index.html"
        if rel_path == "/favicon.ico":
            svg_icon = (
                b'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32">'
                b'<rect width="32" height="32" rx="7" fill="#121416"/>'
                b'<path d="M10 25h12v-2.5H10V25zm1.5-4h9l-1-6.5c1.5-1 2.2-2.6 1.8-4.4-.5-2-2.2-3.4-4.3-3.6L16 5l-1.6 1.8c-2 .7-3.4 2.5-3.4 4.7 0 1.4.6 2.7 1.5 3.6L11.5 21z" fill="#E6C275"/></svg>'
            )
            self._send_bytes(200, svg_icon, "image/svg+xml", "public, max-age=3600")
            return

        candidate = (WEB_DIR / rel_path.lstrip("/")).resolve()
        try:
            candidate.relative_to(WEB_DIR.resolve())
        except ValueError:
            self._send_json(403, {"ok": False, "error": "Forbidden"})
            return

        if not candidate.is_file():
            self._send_json(404, {"ok": False, "error": f"Not found: {rel_path}"})
            return

        mime, _ = mimetypes.guess_type(str(candidate))
        if candidate.suffix == ".js":
            mime = "application/javascript; charset=utf-8"
        elif candidate.suffix == ".css":
            mime = "text/css; charset=utf-8"
        elif candidate.suffix == ".html":
            mime = "text/html; charset=utf-8"
        elif mime is None:
            mime = "application/octet-stream"

        body = candidate.read_bytes()
        self._send_bytes(200, body, mime, "no-cache")

    def do_HEAD(self) -> None:
        parsed = urllib.parse.urlsplit(self.path)
        if parsed.path.startswith("/api/"):
            self._send_json(405, {"ok": False, "error": "Method not allowed"})
            return
        self._serve_static(parsed.path)

    def do_GET(self) -> None:
        parsed = urllib.parse.urlsplit(self.path)
        path = parsed.path

        if path == "/api/status":
            assert ENGINE_MANAGER is not None
            self._send_json(200, ENGINE_MANAGER.get_status())
            return

        self._serve_static(path)

    def do_POST(self) -> None:
        parsed = urllib.parse.urlsplit(self.path)
        path = parsed.path
        assert ENGINE_MANAGER is not None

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
                fen = validate_fen(body.get("fen"))
                moves = validate_moves(body.get("moves"))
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
                fen = validate_fen(body.get("fen"))
                moves = validate_moves(body.get("moves"))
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
        except EngineError as exc:
            self._send_json(503, {"ok": False, "error": str(exc), "engine_ready": False})
        except Exception as exc:
            self._send_json(500, {"ok": False, "error": f"Internal error: {exc}"})


class ThreadedHTTPServer(http.server.ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def main() -> int:
    global ENGINE_MANAGER

    parser = argparse.ArgumentParser(description="FORGED Chess AI local web server")
    parser.add_argument("--host", default="127.0.0.1", help="Bind host (default: 127.0.0.1)")
    parser.add_argument("--port", type=int, default=8090, help="Bind port (default: 8090)")
    parser.add_argument("--engine", default=str(DEFAULT_ENGINE_PATH), help="Path to engine.exe")
    parser.add_argument("--nnue", default=str(DEFAULT_NNUE_PATH), help="Path to nnue.bin")
    parser.add_argument("--hash", type=int, default=64, help="Engine Hash option in MB (default: 64)")
    args = parser.parse_args()

    engine_path = Path(args.engine).resolve()
    nnue_path = Path(args.nnue).resolve()
    ENGINE_MANAGER = EngineManager(engine_path=engine_path, nnue_path=nnue_path, hash_mb=args.hash)

    # Warm-check status without failing if engine.exe isn't built yet
    status = ENGINE_MANAGER.get_status()
    server = ThreadedHTTPServer((args.host, args.port), ChessHTTPHandler)

    def handle_signal(_signum, _frame) -> None:
        threading.Thread(target=server.shutdown, daemon=True).start()

    signal.signal(signal.SIGINT, handle_signal)
    if hasattr(signal, "SIGTERM"):
        signal.signal(signal.SIGTERM, handle_signal)

    print(f"FORGED Chess AI server running at http://{args.host}:{args.port}")
    print(f"  engine : {engine_path} ({'ready' if status['engine_ready'] else status['engine_error']})")
    print(f"  nnue   : {nnue_path} ({'found' if status['nnue_available'] else 'not found, PeSTO fallback'})")
    print(f"  eval   : {status['active_evaluator']}")
    sys.stdout.flush()

    try:
        server.serve_forever(poll_interval=0.25)
    except KeyboardInterrupt:
        pass
    finally:
        ENGINE_MANAGER.stop()
        server.server_close()
        print("Server stopped cleanly.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
