#!/usr/bin/env python3
"""
FORGED Chess AI — Head-to-Head UCI Match Runner (Python stdlib only, NO python-chess).

Plays paired games (colors swapped) from a diverse suite of 32 balanced opening lines,
uses engine.exe's `legal` command `status:` line for exact game termination, and reports
W/D/L, score %, Elo difference, and approximate 95% confidence interval.

Example:
    python trainer/match.py --pairs 20 --movetime 150
    python trainer/match.py --cmd-a "engine/engine.exe --nnue models/nnue.bin" \
                            --cmd-b "engine/engine.exe --pesto" --pairs 32 --movetime 200
"""

from __future__ import annotations

import argparse
import json
import math
import os
import shlex
import subprocess
import sys
import threading
import time
from typing import Dict, List, Optional, Tuple


# 32 balanced, diverse opening move lines (UCI format, 6-10 plies each)
OPENINGS: List[Tuple[str, List[str]]] = [
    ("Ruy Lopez Morphy",        ["e2e4", "e7e5", "g1f3", "b8c6", "f1b5", "a7a6", "b5a4", "g8f6"]),
    ("Ruy Lopez Berlin",        ["e2e4", "e7e5", "g1f3", "b8c6", "f1b5", "g8f6", "e1g1", "f6e4"]),
    ("Italian Giuoco Piano",    ["e2e4", "e7e5", "g1f3", "b8c6", "f1c4", "f8c5", "c2c3", "g8f6"]),
    ("Italian Two Knights",     ["e2e4", "e7e5", "g1f3", "b8c6", "f1c4", "g8f6", "d2d3", "f8c5"]),
    ("Scotch Game",             ["e2e4", "e7e5", "g1f3", "b8c6", "d2d4", "e5d4", "f3d4", "g8f6"]),
    ("Petrov Defense",          ["e2e4", "e7e5", "g1f3", "g8f6", "f3e5", "d7d6", "e5f3", "f6e4"]),
    ("Four Knights",            ["e2e4", "e7e5", "g1f3", "b8c6", "b1c3", "g8f6", "f1b5", "f8b4"]),
    ("Sicilian Najdorf",        ["e2e4", "c7c5", "g1f3", "d7d6", "d2d4", "c5d4", "f3d4", "g8f6", "b1c3", "a7a6"]),
    ("Sicilian Classical",      ["e2e4", "c7c5", "g1f3", "d7d6", "d2d4", "c5d4", "f3d4", "g8f6", "b1c3", "b8c6"]),
    ("Sicilian Dragon",         ["e2e4", "c7c5", "g1f3", "d7d6", "d2d4", "c5d4", "f3d4", "g8f6", "b1c3", "g7g6"]),
    ("Sicilian Scheveningen",   ["e2e4", "c7c5", "g1f3", "e7e6", "d2d4", "c5d4", "f3d4", "b8c6"]),
    ("Sicilian Rossolimo",      ["e2e4", "c7c5", "g1f3", "b8c6", "f1b5", "g7g6", "e1g1", "f8g7"]),
    ("French Advance",          ["e2e4", "e7e6", "d2d4", "d7d5", "e4e5", "c7c5", "c2c3", "b8c6"]),
    ("French Classical",        ["e2e4", "e7e6", "d2d4", "d7d5", "b1c3", "g8f6", "c1g5", "f8e7"]),
    ("French Winawer",          ["e2e4", "e7e6", "d2d4", "d7d5", "b1c3", "f8b4", "e4e5", "c7c5"]),
    ("Caro-Kann Classical",     ["e2e4", "c7c6", "d2d4", "d7d5", "b1c3", "d5e4", "c3e4", "c8f5"]),
    ("Caro-Kann Advance",       ["e2e4", "c7c6", "d2d4", "d7d5", "e4e5", "c8f5", "g1f3", "e7e6"]),
    ("Scandinavian",            ["e2e4", "d7d5", "e4d5", "d8d5", "b1c3", "d5a5", "d2d4", "g8f6"]),
    ("Pirc Defense",            ["e2e4", "d7d6", "d2d4", "g8f6", "b1c3", "g7g6", "g1f3", "f8g7"]),
    ("QGD Orthodox",            ["d2d4", "d7d5", "c2c4", "e7e6", "b1c3", "g8f6", "c1g5", "f8e7"]),
    ("QGD Exchange",            ["d2d4", "d7d5", "c2c4", "e7e6", "b1c3", "g8f6", "c4d5", "e6d5"]),
    ("Queen's Gambit Accepted", ["d2d4", "d7d5", "c2c4", "d5c4", "g1f3", "g8f6", "e2e3", "e7e6"]),
    ("Slav Defense",            ["d2d4", "d7d5", "c2c4", "c7c6", "g1f3", "g8f6", "b1c3", "d5c4"]),
    ("Semi-Slav",               ["d2d4", "d7d5", "c2c4", "c7c6", "g1f3", "g8f6", "b1c3", "e7e6"]),
    ("Nimzo-Indian",            ["d2d4", "g8f6", "c2c4", "e7e6", "b1c3", "f8b4", "e2e3", "e8g8"]),
    ("Queen's Indian",          ["d2d4", "g8f6", "c2c4", "e7e6", "g1f3", "b7b6", "g2g3", "c8b7"]),
    ("King's Indian Classical", ["d2d4", "g8f6", "c2c4", "g7g6", "b1c3", "f8g7", "e2e4", "d7d6"]),
    ("Grunfeld Exchange",       ["d2d4", "g8f6", "c2c4", "g7g6", "b1c3", "d7d5", "c4d5", "f6d5"]),
    ("Catalan Closed",          ["d2d4", "g8f6", "c2c4", "e7e6", "g2g3", "d7d5", "f1g2", "f8e7"]),
    ("English Symmetrical",     ["c2c4", "c7c5", "b1c3", "b8c6", "g1f3", "g8f6", "g2g3", "g7g6"]),
    ("Reti Opening",            ["g1f3", "d7d5", "c2c4", "e7e6", "g2g3", "g8f6", "f1g2", "f8e7"]),
    ("London System",           ["d2d4", "d7d5", "g1f3", "g8f6", "c1f4", "c7c5", "e2e3", "b8c6"]),
]


class UCIEngine:
    """Resilient subprocess wrapper around a UCI engine supporting `legal` helper."""

    def __init__(self, name: str, cmd: List[str], hash_mb: int = 32, extra_options: Optional[Dict[str, str]] = None):
        self.name = name
        self.cmd = cmd
        self.hash_mb = hash_mb
        self.extra_options = extra_options or {}
        self.proc: Optional[subprocess.Popen] = None
        self._reader_thread: Optional[threading.Thread] = None
        self._lines: List[str] = []
        self._cv = threading.Condition()
        self._eof = False

    def start(self) -> None:
        self.stop()
        self._lines.clear()
        self._eof = False
        self.proc = subprocess.Popen(
            self.cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            bufsize=1,
            encoding="utf-8",
            errors="replace",
        )
        self._reader_thread = threading.Thread(target=self._reader_loop, daemon=True)
        self._reader_thread.start()

        self.send("uci")
        self._wait_for_prefix("uciok", timeout=10.0)
        self.send(f"setoption name Hash value {self.hash_mb}")
        for k, v in self.extra_options.items():
            self.send(f"setoption name {k} value {v}")
        self.send("isready")
        self._wait_for_prefix("readyok", timeout=15.0)

    def _reader_loop(self) -> None:
        assert self.proc is not None and self.proc.stdout is not None
        try:
            for line in self.proc.stdout:
                with self._cv:
                    self._lines.append(line.strip())
                    self._cv.notify_all()
        finally:
            with self._cv:
                self._eof = True
                self._cv.notify_all()

    def send(self, command: str) -> None:
        if self.proc is None or self.proc.stdin is None:
            raise RuntimeError(f"{self.name}: process not running")
        try:
            self.proc.stdin.write(command + "\n")
            self.proc.stdin.flush()
        except OSError as exc:
            raise RuntimeError(f"{self.name}: write failed: {exc}") from exc

    def _pop_line(self, deadline: float) -> Optional[str]:
        with self._cv:
            while not self._lines:
                if self._eof:
                    return None
                rem = deadline - time.monotonic()
                if rem <= 0:
                    raise TimeoutError(f"{self.name}: timed out waiting for engine output")
                self._cv.wait(timeout=rem)
            return self._lines.pop(0)

    def _wait_for_prefix(self, prefix: str, timeout: float) -> List[str]:
        deadline = time.monotonic() + timeout
        collected: List[str] = []
        while True:
            line = self._pop_line(deadline)
            if line is None:
                raise RuntimeError(f"{self.name}: engine exited unexpectedly while waiting for '{prefix}'")
            collected.append(line)
            if line.startswith(prefix):
                return collected

    def new_game(self) -> None:
        self.send("ucinewgame")
        self.send("isready")
        self._wait_for_prefix("readyok", timeout=10.0)

    def query_legal(self, moves: List[str], timeout: float = 5.0) -> Tuple[List[str], str]:
        pos_cmd = "position startpos" + (f" moves {' '.join(moves)}" if moves else "")
        self.send(pos_cmd)
        self.send("legal")
        lines = self._wait_for_prefix("status:", timeout=timeout)
        status = "playing"
        legal_moves: List[str] = []
        for ln in lines:
            if ln.startswith("status:"):
                status = ln.split(":", 1)[1].strip()
            elif ln and not ln.startswith("info ") and ln != "none":
                # First non-status line contains space-separated UCI moves
                legal_moves = [tok for tok in ln.split() if len(tok) in (4, 5)]
        return legal_moves, status

    def go(self, moves: List[str], movetime_ms: int, depth: int, timeout: float) -> Tuple[Optional[str], Optional[int]]:
        pos_cmd = "position startpos" + (f" moves {' '.join(moves)}" if moves else "")
        self.send(pos_cmd)
        if depth > 0:
            self.send(f"go depth {depth}")
        else:
            self.send(f"go movetime {movetime_ms}")
        lines = self._wait_for_prefix("bestmove", timeout=timeout)
        bestmove: Optional[str] = None
        last_cp: Optional[int] = None
        for ln in lines:
            if ln.startswith("info "):
                parts = ln.split()
                if "score" in parts:
                    si = parts.index("score")
                    if si + 2 < len(parts):
                        if parts[si + 1] == "cp":
                            try:
                                last_cp = int(parts[si + 2])
                            except ValueError:
                                pass
                        elif parts[si + 1] == "mate":
                            try:
                                m = int(parts[si + 2])
                                last_cp = 30000 if m > 0 else -30000
                            except ValueError:
                                pass
            elif ln.startswith("bestmove"):
                parts = ln.split()
                if len(parts) >= 2 and parts[1] not in ("(none)", "0000", "none"):
                    bestmove = parts[1]
        return bestmove, last_cp

    def stop(self) -> None:
        if self.proc is not None:
            try:
                if self.proc.poll() is None:
                    if self.proc.stdin:
                        try:
                            self.proc.stdin.write("quit\n")
                            self.proc.stdin.flush()
                        except OSError:
                            pass
                    try:
                        self.proc.wait(timeout=2.0)
                    except subprocess.TimeoutExpired:
                        self.proc.kill()
                        self.proc.wait(timeout=2.0)
            finally:
                self.proc = None


def score_to_elo(score: float) -> Optional[float]:
    if score <= 0.0:
        return None
    if score >= 1.0:
        return None
    return -400.0 * math.log10(1.0 / score - 1.0)


def compute_elo_stats(wins: int, draws: int, losses: int) -> Dict[str, Optional[float]]:
    n = wins + draws + losses
    if n == 0:
        return {"score": 0.0, "elo": None, "elo_lo": None, "elo_hi": None, "elo_err": None, "los": None}
    score = (wins + 0.5 * draws) / n
    var = (
        wins * (1.0 - score) ** 2
        + draws * (0.5 - score) ** 2
        + losses * (0.0 - score) ** 2
    ) / n
    se = math.sqrt(var / n) if n > 0 else 0.0

    # Clamp slightly only for CI bounds so finite numbers are shown
    eps = 1e-4
    elo_mid = score_to_elo(score)
    s_lo = max(eps, min(1.0 - eps, score - 1.96 * se))
    s_hi = max(eps, min(1.0 - eps, score + 1.96 * se))
    elo_lo = score_to_elo(s_lo)
    elo_hi = score_to_elo(s_hi)
    elo_err = (elo_hi - elo_lo) / 2.0 if (elo_lo is not None and elo_hi is not None) else None

    # Likelihood of Superiority (normal approximation on decisive games)
    dec = wins + losses
    if dec > 0:
        z = (wins - losses) / math.sqrt(dec)
        los = 0.5 * (1.0 + math.erf(z / math.sqrt(2.0)))
    else:
        los = 0.5

    return {
        "score": score,
        "elo": elo_mid,
        "elo_lo": elo_lo,
        "elo_hi": elo_hi,
        "elo_err": elo_err,
        "los": los,
    }


def play_one_game(
    white: UCIEngine,
    black: UCIEngine,
    opening_moves: List[str],
    movetime_ms: int,
    depth: int,
    max_plies: int,
    move_timeout: float,
) -> Tuple[int, str, List[str]]:
    """
    Returns (result_from_white, reason, all_moves):
      +1 = White wins, 0 = Draw, -1 = Black wins
    """
    white.new_game()
    black.new_game()
    moves = list(opening_moves)

    for _ in range(max_plies):
        stm_is_white = (len(moves) % 2 == 0)
        mover = white if stm_is_white else black

        try:
            legal_moves, status = mover.query_legal(moves, timeout=max(5.0, move_timeout))
        except Exception as exc:
            # Restart stalled engine and award loss
            try:
                mover.start()
            except Exception:
                pass
            return (-1 if stm_is_white else +1), f"legal_error:{exc}", moves

        if status != "playing":
            if status == "checkmate":
                # Side to move is checkmated -> opponent wins
                return (-1 if stm_is_white else +1), "checkmate", moves
            return 0, status, moves

        if not legal_moves:
            return 0, "no_legal_moves", moves

        try:
            bestmove, _cp = mover.go(moves, movetime_ms, depth, timeout=move_timeout)
        except Exception as exc:
            try:
                mover.start()
            except Exception:
                pass
            return (-1 if stm_is_white else +1), f"timeout_or_error:{exc}", moves

        if bestmove is None or bestmove not in legal_moves:
            return (-1 if stm_is_white else +1), f"illegal_move:{bestmove}", moves

        moves.append(bestmove)

    return 0, "max_plies_draw", moves


def parse_cmd_str(cmd_str: str) -> List[str]:
    # On Windows, preserve backslashes properly while splitting flags
    return shlex.split(cmd_str, posix=(os.name != "nt"))


def main() -> int:
    parser = argparse.ArgumentParser(description="Head-to-head paired UCI match runner (stdlib only)")
    parser.add_argument("--name-a", default="NNUE", help="Display name for Engine A")
    parser.add_argument("--name-b", default="PeSTO", help="Display name for Engine B")
    parser.add_argument("--cmd-a", default="engine/engine.exe --nnue models/nnue.bin", help="Command line for Engine A")
    parser.add_argument("--cmd-b", default="engine/engine.exe --pesto", help="Command line for Engine B")
    parser.add_argument("--pairs", type=int, default=32, help="Number of opening pairs (2 games each, max 32)")
    parser.add_argument("--movetime", type=int, default=150, help="Move time in milliseconds (if --depth 0)")
    parser.add_argument("--depth", type=int, default=0, help="Fixed search depth (overrides --movetime when > 0)")
    parser.add_argument("--hash", type=int, default=32, help="Hash table size in MB per engine")
    parser.add_argument("--max-plies", type=int, default=260, help="Max plies after opening before draw adjudication")
    parser.add_argument("--json", dest="json_out", default="", help="Optional path to write JSON match summary")
    parser.add_argument("--verbose", action="store_true", help="Print every game result")
    args = parser.parse_args()

    num_pairs = max(1, min(args.pairs, len(OPENINGS)))
    total_games = num_pairs * 2
    move_timeout = max(10.0, (args.movetime / 1000.0) * 6.0 + 8.0) if args.depth <= 0 else 45.0

    cmd_a = parse_cmd_str(args.cmd_a)
    cmd_b = parse_cmd_str(args.cmd_b)

    print(f"=== FORGED UCI Match: {args.name_a} vs {args.name_b} ===")
    print(f"Engine A: {' '.join(cmd_a)}")
    print(f"Engine B: {' '.join(cmd_b)}")
    tc_str = f"depth {args.depth}" if args.depth > 0 else f"movetime {args.movetime} ms"
    print(f"Format:   {num_pairs} opening pairs ({total_games} games), {tc_str}, Hash={args.hash} MB")

    eng_a = UCIEngine(args.name_a, cmd_a, hash_mb=args.hash)
    eng_b = UCIEngine(args.name_b, cmd_b, hash_mb=args.hash)

    wins_a = 0
    draws = 0
    losses_a = 0
    reasons: Dict[str, int] = {}
    t_start = time.monotonic()

    try:
        eng_a.start()
        eng_b.start()

        game_no = 0
        for p_idx in range(num_pairs):
            op_name, op_moves = OPENINGS[p_idx]
            for swap in (False, True):
                game_no += 1
                if not swap:
                    white, black = eng_a, eng_b
                    a_color = "W"
                else:
                    white, black = eng_b, eng_a
                    a_color = "B"

                res_w, reason, moves = play_one_game(
                    white, black, op_moves,
                    movetime_ms=args.movetime,
                    depth=args.depth,
                    max_plies=args.max_plies,
                    move_timeout=move_timeout,
                )
                reasons[reason] = reasons.get(reason, 0) + 1

                if res_w == 0:
                    draws += 1
                    outcome_a = "D"
                elif (res_w == 1 and a_color == "W") or (res_w == -1 and a_color == "B"):
                    wins_a += 1
                    outcome_a = "W"
                else:
                    losses_a += 1
                    outcome_a = "L"

                if args.verbose or game_no % 4 == 0 or game_no == total_games:
                    st = compute_elo_stats(wins_a, draws, losses_a)
                    elo_s = f"{st['elo']:+.1f}" if st["elo"] is not None else ("+inf" if st["score"] == 1.0 else "-inf")
                    print(
                        f"[{game_no:3d}/{total_games}] {op_name:<24} A={a_color} -> {outcome_a} ({reason}, {len(moves)}p) "
                        f"| W/D/L={wins_a}/{draws}/{losses_a} ({st['score']*100:.1f}%) Elo={elo_s}",
                        flush=True,
                    )
    finally:
        eng_a.stop()
        eng_b.stop()

    elapsed = time.monotonic() - t_start
    st = compute_elo_stats(wins_a, draws, losses_a)
    print("\n=== Final Match Result ===")
    print(f"{args.name_a} vs {args.name_b}: +{wins_a} ={draws} -{losses_a} ({wins_a + draws + losses_a} games in {elapsed:.1f}s)")
    print(f"Score: {st['score']*100:.2f}%")
    if st["elo"] is not None:
        print(
            f"Elo diff ({args.name_a} - {args.name_b}): {st['elo']:+.1f} "
            f"+/- {st['elo_err']:.1f} (95% CI: [{st['elo_lo']:+.1f}, {st['elo_hi']:+.1f}])"
        )
    else:
        bound = "> +400" if st["score"] >= 1.0 else "< -400"
        print(f"Elo diff ({args.name_a} - {args.name_b}): {bound} (degenerate 0%/100% score)")
    print(f"LOS: {st['los']*100:.1f}%")
    print(f"Termination reasons: {json.dumps(reasons)}")

    if args.json_out:
        out_dir = os.path.dirname(args.json_out)
        if out_dir:
            os.makedirs(out_dir, exist_ok=True)
        payload = {
            "name_a": args.name_a,
            "name_b": args.name_b,
            "cmd_a": args.cmd_a,
            "cmd_b": args.cmd_b,
            "pairs": num_pairs,
            "games": wins_a + draws + losses_a,
            "movetime_ms": args.movetime,
            "depth": args.depth,
            "wins_a": wins_a,
            "draws": draws,
            "losses_a": losses_a,
            "score_a": st["score"],
            "elo": st["elo"],
            "elo_err_95": st["elo_err"],
            "elo_ci_95": [st["elo_lo"], st["elo_hi"]],
            "los": st["los"],
            "reasons": reasons,
            "elapsed_sec": elapsed,
        }
        with open(args.json_out, "w", encoding="utf-8") as f:
            json.dump(payload, f, indent=2)
        print(f"Saved JSON summary to {args.json_out}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
