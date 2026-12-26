"""
Direct UCI-vs-UCI match: FORGED NNUE (trained from scratch on 15.7M GM positions)
vs Official Stockfish 19 calibrated to 2882 Elo (Magnus Carlsen's peak classical rating).

Zero browser, zero CAPTCHA, pure UCI stdin/stdout pipes.
Also generates a self-contained animated HTML replay viewer so you can watch every move.
"""

from __future__ import annotations

import argparse
import html
import json
import subprocess
import sys
import time
from datetime import datetime
from pathlib import Path
from typing import Dict, List, Optional, Tuple

ROOT = Path(__file__).resolve().parent
ENGINE_PATH = ROOT / "engine" / "engine.exe"
NNUE_PATH = ROOT / "models" / "nnue.bin"
FILES = "abcdefgh"

START_BOARD: Dict[str, str] = {
    "a1": "wr", "b1": "wn", "c1": "wb", "d1": "wq", "e1": "wk", "f1": "wb", "g1": "wn", "h1": "wr",
    "a2": "wp", "b2": "wp", "c2": "wp", "d2": "wp", "e2": "wp", "f2": "wp", "g2": "wp", "h2": "wp",
    "a7": "bp", "b7": "bp", "c7": "bp", "d7": "bp", "e7": "bp", "f7": "bp", "g7": "bp", "h7": "bp",
    "a8": "br", "b8": "bn", "c8": "bb", "d8": "bq", "e8": "bk", "f8": "bb", "g8": "bn", "h8": "br",
}


def find_stockfish() -> Path:
    sf_dir = ROOT / "opponents" / "stockfish"
    hits = sorted(sf_dir.rglob("*.exe"))
    if not hits:
        raise FileNotFoundError(f"No Stockfish executable found under {sf_dir}")
    return hits[0]


def apply_uci(board: Dict[str, str], uci: str) -> Dict[str, str]:
    nxt = dict(board)
    f_sq, t_sq = uci[:2], uci[2:4]
    promo = uci[4].lower() if len(uci) > 4 else None
    pc = nxt.pop(f_sq, None)
    if not pc:
        return nxt
    if pc[1] == "p" and f_sq[0] != t_sq[0] and t_sq not in nxt:
        nxt.pop(t_sq[0] + f_sq[1], None)
    if pc[1] == "k" and abs(FILES.index(t_sq[0]) - FILES.index(f_sq[0])) == 2:
        rank = f_sq[1]
        if t_sq[0] == "g":
            rook = nxt.pop("h" + rank, None)
            if rook:
                nxt["f" + rank] = rook
        elif t_sq[0] == "c":
            rook = nxt.pop("a" + rank, None)
            if rook:
                nxt["d" + rank] = rook
    nxt[t_sq] = (pc[0] + promo) if promo else pc
    return nxt


def board_to_fen_pieces(board: Dict[str, str]) -> str:
    rows = []
    for r in range(8, 0, -1):
        empty = 0
        row = ""
        for f in FILES:
            pc = board.get(f + str(r))
            if not pc:
                empty += 1
            else:
                if empty:
                    row += str(empty)
                    empty = 0
                row += pc[1].upper() if pc[0] == "w" else pc[1]
        if empty:
            row += str(empty)
        rows.append(row)
    return "/".join(rows)


def uci_to_san(board: Dict[str, str], uci: str, legal_moves: List[str], suffix: str = "") -> str:
    f_sq, t_sq = uci[:2], uci[2:4]
    promo = uci[4].upper() if len(uci) > 4 else ""
    pc = board.get(f_sq, "")
    if not pc:
        return uci
    is_cap = t_sq in board or (pc[1] == "p" and f_sq[0] != t_sq[0])
    if pc[1] == "k" and abs(FILES.index(t_sq[0]) - FILES.index(f_sq[0])) == 2:
        return ("O-O" if t_sq[0] == "g" else "O-O-O") + suffix
    if pc[1] == "p":
        s = (f_sq[0] + "x" + t_sq) if is_cap else t_sq
        return s + ("=" + promo if promo else "") + suffix
    letter = pc[1].upper()
    others = [
        m for m in legal_moves
        if m[:2] != f_sq and m[2:4] == t_sq and board.get(m[:2]) == pc
    ]
    disambig = ""
    if others:
        if not any(m[0] == f_sq[0] for m in others):
            disambig = f_sq[0]
        elif not any(m[1] == f_sq[1] for m in others):
            disambig = f_sq[1]
        else:
            disambig = f_sq
    return letter + disambig + ("x" if is_cap else "") + t_sq + suffix


class UCIEngine:
    def __init__(self, cmd: List[str], options: Optional[Dict[str, str]] = None):
        self.proc = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            bufsize=1,
        )
        self._send("uci")
        self.uci_lines = self._read_until("uciok")
        for k, v in (options or {}).items():
            self._send(f"setoption name {k} value {v}")
        self._send("isready")
        self._read_until("readyok")

    def _send(self, line: str) -> None:
        assert self.proc.stdin is not None
        self.proc.stdin.write(line + "\n")
        self.proc.stdin.flush()

    def _read_until(self, token: str) -> List[str]:
        assert self.proc.stdout is not None
        out = []
        while True:
            raw = self.proc.stdout.readline()
            if not raw:
                raise RuntimeError(f"Engine exited waiting for {token}")
            line = raw.strip()
            out.append(line)
            if line == token or line.startswith(token + " "):
                return out

    def legal_and_status(self, moves: List[str]) -> Tuple[List[str], str]:
        pos = "position startpos" + (f" moves {' '.join(moves)}" if moves else "")
        self._send(pos)
        self._send("legal")
        self._send("isready")
        lines = self._read_until("readyok")
        legal: List[str] = []
        status = "unknown"
        for line in lines:
            if line.startswith("status:"):
                status = line.split(":", 1)[1].strip()
            elif line and line not in ("none", "readyok") and not line.startswith(("info ", "FORGED")):
                legal = line.split()
        return legal, status

    def go(self, moves: List[str], movetime_ms: int) -> Tuple[str, dict]:
        pos = "position startpos" + (f" moves {' '.join(moves)}" if moves else "")
        self._send(pos)
        self._send(f"go movetime {movetime_ms}")
        assert self.proc.stdout is not None
        meta = {"depth": 0, "score_cp": None, "mate": None, "nodes": 0, "nps": 0, "time_ms": 0}
        while True:
            raw = self.proc.stdout.readline()
            if not raw:
                raise RuntimeError("Engine exited during search")
            line = raw.strip()
            if line.startswith("info ") and " depth " in line and " pv " in line:
                parts = line.split()
                for i, p in enumerate(parts):
                    if p == "depth" and i + 1 < len(parts):
                        meta["depth"] = int(parts[i + 1])
                    elif p == "score" and i + 2 < len(parts):
                        if parts[i + 1] == "cp":
                            meta["score_cp"] = int(parts[i + 2])
                            meta["mate"] = None
                        elif parts[i + 1] == "mate":
                            meta["mate"] = int(parts[i + 2])
                    elif p == "nodes" and i + 1 < len(parts):
                        meta["nodes"] = int(parts[i + 1])
                    elif p == "nps" and i + 1 < len(parts):
                        meta["nps"] = int(parts[i + 1])
                    elif p == "time" and i + 1 < len(parts):
                        meta["time_ms"] = int(parts[i + 1])
                    elif p == "pv":
                        break
            elif line.startswith("bestmove "):
                return line.split()[1], meta

    def close(self) -> None:
        try:
            self._send("quit")
            self.proc.wait(timeout=2)
        except Exception:
            self.proc.kill()


def generate_html_replay(out_path: Path, data: dict) -> None:
    payload = json.dumps(data)
    white_name = html.escape(data["white"])
    black_name = html.escape(data["black"])
    result = html.escape(data["result"])
    termination = html.escape(data["termination"])
    elo = data["opponent_elo"]

    top_tag = html.escape(data.get("black_tag", f"Calibrated {elo} Elo"))
    bot_tag = html.escape(data.get("white_tag", "771 KB from-scratch NNUE"))

    page = f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width,initial-scale=1" />
<title>{white_name} vs {black_name} — Live Replay</title>
<style>
  :root {{
    --bg:#121416; --panel:#1A1C1E; --panel2:#222528; --border:#363023;
    --text:#E2E2E5; --muted:#B8AEA0; --dim:#8E8578; --brass:#E6C275; --teal:#A0CFCD; --ember:#B84A24;
    --light:#D7CDB8; --dark:#636B6E;
  }}
  * {{ box-sizing:border-box; }}
  body {{ margin:0; background:var(--bg); color:var(--text); font-family:Lato,-apple-system,Segoe UI,Roboto,sans-serif; min-height:100vh; display:flex; flex-direction:column; align-items:center; padding:14px 16px 24px; }}
  header {{ width:100%; max-width:980px; display:flex; justify-content:space-between; align-items:center; gap:12px; padding-bottom:10px; border-bottom:1px solid var(--border); margin-bottom:14px; flex-wrap:wrap; }}
  h1 {{ margin:0; font-family:Georgia,serif; font-size:22px; font-weight:600; color:var(--text); }}
  .badge {{ font-family:Consolas,monospace; font-size:12px; padding:4px 10px; border-radius:999px; border:1px solid rgba(230,194,117,0.45); color:var(--brass); background:rgba(230,194,117,0.1); }}
  .layout {{ width:100%; max-width:980px; display:grid; grid-template-columns:28px minmax(280px,540px) minmax(260px,1fr); gap:12px; align-items:start; }}
  .eval-wrap {{ height:min(540px,calc(100vh - 150px)); background:#202327; border:1px solid var(--border); border-radius:6px; position:relative; overflow:hidden; display:flex; flex-direction:column; justify-content:flex-end; }}
  .eval-fill {{ width:100%; background:#E8E0CF; height:50%; transition:height 260ms ease; }}
  .eval-mid {{ position:absolute; top:50%; left:0; right:0; height:1px; background:rgba(184,74,36,0.5); }}
  .eval-txt {{ position:absolute; bottom:4px; left:0; right:0; text-align:center; font-family:Consolas,monospace; font-size:9px; font-weight:700; color:#1A1C1E; }}
  .board-col {{ display:flex; flex-direction:column; gap:6px; }}
  .pbar {{ display:flex; justify-content:space-between; align-items:center; background:var(--panel); border:1px solid var(--border); border-radius:8px; padding:6px 10px; font-size:13px; font-weight:600; }}
  .board {{ width:100%; aspect-ratio:1/1; display:grid; grid-template-columns:repeat(8,1fr); grid-template-rows:repeat(8,1fr); border:1px solid var(--border); border-radius:8px; overflow:hidden; box-shadow:0 16px 40px rgba(0,0,0,0.45); }}
  .sq {{ position:relative; display:flex; align-items:center; justify-content:center; }}
  .sq.l {{ background:var(--light); }} .sq.d {{ background:var(--dark); }}
  .sq.hl::after {{ content:""; position:absolute; inset:0; background:rgba(160,207,205,0.4); pointer-events:none; }}
  .sq svg {{ width:86%; height:86%; position:relative; z-index:2; }}
  .side {{ background:var(--panel); border:1px solid var(--border); border-radius:10px; padding:12px; display:flex; flex-direction:column; gap:10px; max-height:calc(100vh - 96px); }}
  .controls {{ display:flex; gap:6px; flex-wrap:wrap; }}
  button {{ background:var(--panel2); color:var(--text); border:1px solid var(--border); border-radius:8px; padding:7px 11px; font-size:12px; font-weight:600; cursor:pointer; }}
  button:hover {{ border-color:var(--brass); color:var(--brass); }}
  button.primary {{ background:var(--brass); color:#241900; border-color:var(--brass); }}
  .stats {{ display:grid; grid-template-columns:repeat(3,1fr); gap:6px; font-family:Consolas,monospace; }}
  .stat {{ background:var(--bg); border:1px solid rgba(255,255,255,0.06); border-radius:6px; padding:6px 8px; }}
  .stat label {{ display:block; font-size:9px; color:var(--dim); text-transform:uppercase; letter-spacing:.4px; }}
  .stat span {{ font-size:13px; color:var(--brass); font-weight:600; }}
  .moves {{ flex:1; overflow-y:auto; background:var(--bg); border:1px solid rgba(255,255,255,0.06); border-radius:6px; padding:6px; max-height:360px; font-family:Consolas,monospace; font-size:12.5px; }}
  .mrow {{ display:grid; grid-template-columns:34px 1fr 1fr; padding:2px 4px; border-radius:4px; }}
  .mnum {{ color:var(--dim); }}
  .mcell {{ padding:2px 6px; border-radius:4px; cursor:pointer; color:var(--muted); }}
  .mcell:hover {{ background:var(--panel2); color:var(--text); }}
  .mcell.active {{ background:rgba(230,194,117,0.2); color:var(--brass); font-weight:700; }}
  .speed {{ display:flex; align-items:center; gap:8px; font-size:12px; color:var(--dim); }}
  .res {{ font-size:12px; color:var(--teal); }}
  @media (max-width:860px) {{ .layout {{ grid-template-columns:22px 1fr; }} .side {{ grid-column:1/-1; max-height:none; }} }}
</style>
</head>
<body>
<header>
  <h1>{white_name} vs {black_name}</h1>
  <span class="badge">Result: {result} ({termination})</span>
</header>
<div class="layout">
  <div class="eval-wrap"><div class="eval-fill" id="ef"></div><div class="eval-mid"></div><div class="eval-txt" id="et">0.0</div></div>
  <div class="board-col">
    <div class="pbar"><span>{black_name}</span><span class="res">{top_tag}</span></div>
    <div class="board" id="board"></div>
    <div class="pbar"><span>{white_name}</span><span class="res">{bot_tag}</span></div>
  </div>
  <div class="side">
    <div class="controls">
      <button id="bStart">|&lt;</button>
      <button id="bPrev">&lt;</button>
      <button id="bPlay" class="primary">Play</button>
      <button id="bNext">&gt;</button>
      <button id="bEnd">&gt;|</button>
    </div>
    <div class="speed">Speed: <input type="range" id="spd" min="200" max="1600" step="100" value="700" /> <span id="spdv">0.7s</span></div>
    <div class="stats">
      <div class="stat"><label>Move</label><span id="sMove">0</span></div>
      <div class="stat"><label>Eval (W)</label><span id="sEval">0.0</span></div>
      <div class="stat"><label>Depth</label><span id="sDepth">—</span></div>
    </div>
    <div class="moves" id="moves"></div>
  </div>
</div>
<script>
const DATA = {payload};
const W="#F5EFE2", WS="#1C1F23", B="#202327", BH="#CFC6B6";
const SVG = {{
  wk:`<svg viewBox="0 0 45 45"><g fill="none" stroke="${{WS}}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M22.5 11.6V6M20 8h5"/><path d="M22.5 25s4.5-7.5 3-10.5c0 0-1-2.5-3-2.5s-3 2.5-3 2.5c-1.5 3 3 10.5 3 10.5" fill="${{W}}"/><path d="M11.5 37c5.5 3.5 15.5 3.5 21 0v-7s9-4.5 6-10.5c-4-6.5-13.5-3.5-16 4V27v-3.5c-3.5-7.5-13-10.5-16-4-3 6 5 10 5 10V37z" fill="${{W}}"/></g></svg>`,
  wq:`<svg viewBox="0 0 45 45"><g fill="${{W}}" stroke="${{WS}}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><circle cx="6" cy="12" r="2.2"/><circle cx="14" cy="9" r="2.2"/><circle cx="22.5" cy="8" r="2.2"/><circle cx="31" cy="9" r="2.2"/><circle cx="39" cy="12" r="2.2"/><path d="M9 26c8.5-1.5 21-1.5 27 0l2-12-7 11V11l-5.5 13.5-3-15-3 15-5.5-14V25L7 14l2 12z"/><path d="M9 26c0 2 1.5 2 2.5 4 1 1.5 1 1 .5 3.5-1.5 1-1.5 2.5-1.5 2.5-1.5 1.5.5 2.5.5 2.5 6.5 1 16.5 1 23 0 0 0 1.5-1 0-2.5 0 0 .5-1.5-1-2.5-.5-2.5-.5-2 .5-3.5 1-2 2.5-2 2.5-4-8.5-1.5-18.5-1.5-27 0z"/></g></svg>`,
  wr:`<svg viewBox="0 0 45 45"><g fill="${{W}}" stroke="${{WS}}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M9 39h27v-3H9v3zm3-3v-4h21v4H12zm-1-22V9h4v2h5V9h5v2h5V9h4v5"/><path d="M34 14l-3 3H14l-3-3M31 17v12.5H14V17M31 29.5l1.5 2.5h-20l1.5-2.5"/></g></svg>`,
  wb:`<svg viewBox="0 0 45 45"><g fill="none" stroke="${{WS}}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><g fill="${{W}}"><path d="M9 36c3.4-1 10.1.4 13.5-2 3.4 2.4 10.1 1 13.5 2 0 0 1.6.5 3 2-.7 1-1.6 1-3 .5-3.4-1-10.1.5-13.5-1-3.4 1.5-10.1 0-13.5 1-1.4.5-2.3.5-3-.5 1.4-1.9 3-2 3-2z"/><path d="M15 32c2.5 2.5 12.5 2.5 15 0 .5-1.5 0-2 0-2 0-2.5-2.5-4-2.5-4 5.5-1.5 6-11.5-5-15.5-11 4-10.5 14-5 15.5 0 0-2.5 1.5-2.5 4 0 0-.5.5 0 2z"/><circle cx="22.5" cy="8" r="2.5"/></g><path d="M17.5 26h10M15 30h15m-7.5-14.5v5M20 18h5"/></g></svg>`,
  wn:`<svg viewBox="0 0 45 45"><g fill="${{W}}" stroke="${{WS}}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M22 10c10.5 1 16.5 8 16 29H15c0-9 10-6.5 8-21"/><path d="M24 18c.38 2.91-5.55 7.37-8 9-3 2-2.82 4.34-5 4-1.04-.94 1.41-3.04 0-3-1 0 .19 1.23-1 2-1 0-4 1-4-4 0-2 6-12 6-12s1.89-1.9 2-3.5c-.73-.99-.5-2-.5-3 1-1 3 2.5 3 2.5h2s.78-1.99 2.5-3c1 0 1 3 1 3"/></g></svg>`,
  wp:`<svg viewBox="0 0 45 45"><path d="M22.5 9c-2.21 0-4 1.79-4 4 0 .89.29 1.71.78 2.38C17.33 16.5 16 18.59 16 21c0 2.03.94 3.84 2.41 5.03-3 1.06-7.41 5.55-7.41 13.47h23c0-7.92-4.41-12.41-7.41-13.47 1.47-1.19 2.41-3 2.41-5.03 0-2.41-1.33-4.5-3.28-5.62.49-.67.78-1.49.78-2.38 0-2.21-1.79-4-4-4z" fill="${{W}}" stroke="${{WS}}" stroke-width="1.5"/></svg>`,
  bk:`<svg viewBox="0 0 45 45"><g fill="none" stroke="${{BH}}" stroke-width="1.25" stroke-linecap="round" stroke-linejoin="round"><path d="M22.5 11.6V6M20 8h5" stroke-width="1.7"/><path d="M22.5 25s4.5-7.5 3-10.5c0 0-1-2.5-3-2.5s-3 2.5-3 2.5c-1.5 3 3 10.5 3 10.5" fill="${{B}}"/><path d="M11.5 37c5.5 3.5 15.5 3.5 21 0v-7s9-4.5 6-10.5c-4-6.5-13.5-3.5-16 4V27v-3.5c-3.5-7.5-13-10.5-16-4-3 6 5 10 5 10V37z" fill="${{B}}"/></g></svg>`,
  bq:`<svg viewBox="0 0 45 45"><g fill="${{B}}" stroke="${{BH}}" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"><circle cx="6" cy="12" r="2.2"/><circle cx="14" cy="9" r="2.2"/><circle cx="22.5" cy="8" r="2.2"/><circle cx="31" cy="9" r="2.2"/><circle cx="39" cy="12" r="2.2"/><path d="M9 26c8.5-1.5 21-1.5 27 0l2-12-7 11V11l-5.5 13.5-3-15-3 15-5.5-14V25L7 14l2 12z"/><path d="M9 26c0 2 1.5 2 2.5 4 1 1.5 1 1 .5 3.5-1.5 1-1.5 2.5-1.5 2.5-1.5 1.5.5 2.5.5 2.5 6.5 1 16.5 1 23 0 0 0 1.5-1 0-2.5 0 0 .5-1.5-1-2.5-.5-2.5-.5-2 .5-3.5 1-2 2.5-2 2.5-4-8.5-1.5-18.5-1.5-27 0z"/></g></svg>`,
  br:`<svg viewBox="0 0 45 45"><g fill="${{B}}" stroke="${{BH}}" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"><path d="M9 39h27v-3H9v3zm3.5-7l1.5-2.5h17l1.5 2.5h-20zm-.5 4v-4h21v4H12z"/><path d="M14 29.5v-13h17v13H14zM14 16.5L11 14h23l-3 2.5H14zM11 14V9h4v2h5V9h5v2h5V9h4v5H11z"/></g></svg>`,
  bb:`<svg viewBox="0 0 45 45"><g fill="none" stroke="${{BH}}" stroke-width="1.25" stroke-linecap="round" stroke-linejoin="round"><g fill="${{B}}"><path d="M9 36c3.4-1 10.1.4 13.5-2 3.4 2.4 10.1 1 13.5 2 0 0 1.6.5 3 2-.7 1-1.6 1-3 .5-3.4-1-10.1.5-13.5-1-3.4 1.5-10.1 0-13.5 1-1.4.5-2.3.5-3-.5 1.4-1.9 3-2 3-2z"/><path d="M15 32c2.5 2.5 12.5 2.5 15 0 .5-1.5 0-2 0-2 0-2.5-2.5-4-2.5-4 5.5-1.5 6-11.5-5-15.5-11 4-10.5 14-5 15.5 0 0-2.5 1.5-2.5 4 0 0-.5.5 0 2z"/><circle cx="22.5" cy="8" r="2.5"/></g><path d="M17.5 26h10M15 30h15m-7.5-14.5v5M20 18h5"/></g></svg>`,
  bn:`<svg viewBox="0 0 45 45"><g fill="${{B}}" stroke="${{BH}}" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"><path d="M22 10c10.5 1 16.5 8 16 29H15c0-9 10-6.5 8-21"/><path d="M24 18c.38 2.91-5.55 7.37-8 9-3 2-2.82 4.34-5 4-1.04-.94 1.41-3.04 0-3-1 0 .19 1.23-1 2-1 0-4 1-4-4 0-2 6-12 6-12s1.89-1.9 2-3.5c-.73-.99-.5-2-.5-3 1-1 3 2.5 3 2.5h2s.78-1.99 2.5-3c1 0 1 3 1 3"/></g></svg>`,
  bp:`<svg viewBox="0 0 45 45"><path d="M22.5 9c-2.21 0-4 1.79-4 4 0 .89.29 1.71.78 2.38C17.33 16.5 16 18.59 16 21c0 2.03.94 3.84 2.41 5.03-3 1.06-7.41 5.55-7.41 13.47h23c0-7.92-4.41-12.41-7.41-13.47 1.47-1.19 2.41-3 2.41-5.03 0-2.41-1.33-4.5-3.28-5.62.49-.67.78-1.49.78-2.38 0-2.21-1.79-4-4-4z" fill="${{B}}" stroke="${{BH}}" stroke-width="1.25"/></svg>`
}};
const FILES="abcdefgh";
let idx=0, timer=null;
function parseFen(fen) {{
  const grid=[];
  for (const row of fen.split("/")) {{
    for (const ch of row) {{
      if (ch>="1" && ch<="8") for (let i=0;i<+ch;i++) grid.push(null);
      else grid.push((ch===ch.toUpperCase()?"w":"b")+ch.toLowerCase());
    }}
  }}
  return grid;
}}
function fmtEval(m) {{
  if (!m) return "0.0";
  if (m.white_mate !== null && m.white_mate !== undefined) return (m.white_mate>0?"+M":"-M")+Math.abs(m.white_mate);
  if (m.white_cp === null || m.white_cp === undefined) return "0.0";
  const v = m.white_cp/100; return Math.abs(v)<0.05?"0.0":(v>0?"+":"")+v.toFixed(1);
}}
function render() {{
  const fen = DATA.fens[idx];
  const grid = parseFen(fen);
  const mv = idx>0 ? DATA.moves[idx-1] : null;
  const fSq = mv ? mv.uci.slice(0,2) : "", tSq = mv ? mv.uci.slice(2,4) : "";
  const b = document.getElementById("board");
  b.innerHTML="";
  for (let i=0;i<64;i++) {{
    const r=Math.floor(i/8), c=i%8;
    const sq=FILES[c]+(8-r);
    const d=document.createElement("div");
    d.className="sq "+((r+c)%2===0?"l":"d")+((sq===fSq||sq===tSq)?" hl":"");
    if (grid[i]) d.innerHTML=SVG[grid[i]];
    b.appendChild(d);
  }}
  const ev = fmtEval(mv);
  const cp = mv ? (mv.white_mate!==null && mv.white_mate!==undefined ? (mv.white_mate>0?1200:-1200) : (mv.white_cp||0)) : 25;
  const pct = Math.max(4, Math.min(96, 100/(1+Math.exp(-cp/260))));
  document.getElementById("ef").style.height = pct+"%";
  document.getElementById("et").textContent = ev;
  document.getElementById("sMove").textContent = idx+"/"+DATA.moves.length;
  document.getElementById("sEval").textContent = ev;
  document.getElementById("sDepth").textContent = mv && mv.depth ? "d"+mv.depth : "—";
  document.querySelectorAll(".mcell").forEach(el => el.classList.toggle("active", +el.dataset.i===idx));
  const act = document.querySelector(".mcell.active");
  if (act) act.scrollIntoView({{block:"nearest"}});
}}
function buildMoves() {{
  const box = document.getElementById("moves"); box.innerHTML="";
  for (let i=0;i<DATA.moves.length;i+=2) {{
    const row=document.createElement("div"); row.className="mrow";
    const num=document.createElement("div"); num.className="mnum"; num.textContent=(i/2+1)+"."; row.appendChild(num);
    const c1=document.createElement("div"); c1.className="mcell"; c1.dataset.i=i+1; c1.textContent=DATA.moves[i].san; c1.onclick=()=>{{stop();idx=i+1;render();}}; row.appendChild(c1);
    const c2=document.createElement("div"); c2.className="mcell"; if (DATA.moves[i+1]) {{ c2.dataset.i=i+2; c2.textContent=DATA.moves[i+1].san; c2.onclick=()=>{{stop();idx=i+2;render();}}; }} row.appendChild(c2);
    box.appendChild(row);
  }}
}}
function stop() {{ if (timer) {{ clearInterval(timer); timer=null; document.getElementById("bPlay").textContent="Play"; }} }}
function toggle() {{
  if (timer) return stop();
  if (idx>=DATA.moves.length) idx=0;
  const ms=+document.getElementById("spd").value;
  document.getElementById("bPlay").textContent="Pause";
  timer=setInterval(()=>{{ if (idx<DATA.moves.length) {{ idx++; render(); }} else stop(); }}, ms);
}}
document.getElementById("bStart").onclick=()=>{{stop();idx=0;render();}};
document.getElementById("bPrev").onclick=()=>{{stop();if(idx>0)idx--;render();}};
document.getElementById("bNext").onclick=()=>{{stop();if(idx<DATA.moves.length)idx++;render();}};
document.getElementById("bEnd").onclick=()=>{{stop();idx=DATA.moves.length;render();}};
document.getElementById("bPlay").onclick=toggle;
document.getElementById("spd").oninput=(e)=>{{document.getElementById("spdv").textContent=(e.target.value/1000).toFixed(1)+"s"; if(timer){{stop();toggle();}}}};
window.addEventListener("keydown",(e)=>{{if(e.key==="ArrowRight"){{stop();if(idx<DATA.moves.length)idx++;render();}}else if(e.key==="ArrowLeft"){{stop();if(idx>0)idx--;render();}}else if(e.key===" "){{e.preventDefault();toggle();}}}});
buildMoves(); render();
setTimeout(toggle, 400);
</script>
</body>
</html>
"""
    out_path.write_text(page, encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--elo", type=int, default=2882)
    ap.add_argument("--movetime", type=int, default=400)
    ap.add_argument("--nnue-movetime", type=int, default=None)
    ap.add_argument("--sf-movetime", type=int, default=None)
    ap.add_argument("--nnue-side", choices=["w", "b"], default="w")
    ap.add_argument("--max-plies", type=int, default=240)
    ap.add_argument("--replay", required=True, help="Output HTML replay path")
    ap.add_argument("--pgn", required=True, help="Output PGN path")
    args = ap.parse_args()

    nnue_mt = args.nnue_movetime if args.nnue_movetime is not None else args.movetime
    sf_mt = args.sf_movetime if args.sf_movetime is not None else args.movetime

    sf_path = find_stockfish()
    nnue = UCIEngine([str(ENGINE_PATH), "--nnue", str(NNUE_PATH)], {"Hash": "128"})
    sf = UCIEngine(
        [str(sf_path)],
        {"Threads": "2", "Hash": "64", "UCI_LimitStrength": "true", "UCI_Elo": str(args.elo)},
    )

    nnue_label = f"FORGED NNUE ({nnue_mt/1000:.1f}s/move)"
    sf_label = f"Stockfish 19 ({args.elo} Elo)"
    white_name = nnue_label if args.nnue_side == "w" else sf_label
    black_name = sf_label if args.nnue_side == "w" else nnue_label
    white_tag = f"771 KB NNUE · Deep {nnue_mt/1000:.1f}s" if args.nnue_side == "w" else f"Calibrated {args.elo} Elo · {sf_mt/1000:.1f}s"
    black_tag = f"Calibrated {args.elo} Elo · {sf_mt/1000:.1f}s" if args.nnue_side == "w" else f"771 KB NNUE · Deep {nnue_mt/1000:.1f}s"

    moves: List[str] = []
    move_log: List[dict] = []
    cur_board = dict(START_BOARD)
    fens = [board_to_fen_pieces(cur_board)]
    result = "*"
    termination = "max_plies"
    t0 = time.time()

    print(f"MATCH: {white_name} (White) vs {black_name} (Black) | NNUE={nnue_mt}ms SF={sf_mt}ms", flush=True)
    try:
        for ply in range(args.max_plies):
            stm = "w" if ply % 2 == 0 else "b"
            legal, status = nnue.legal_and_status(moves)
            if status != "playing":
                termination = status
                result = ("0-1" if stm == "w" else "1-0") if status == "checkmate" else "1/2-1/2"
                break

            active = nnue if stm == args.nnue_side else sf
            mt = nnue_mt if stm == args.nnue_side else sf_mt
            uci, meta = active.go(moves, mt)
            if uci not in legal:
                print(f"ERROR illegal {uci} from {stm}", flush=True)
                break

            moves.append(uci)
            _, next_status = nnue.legal_and_status(moves)
            suffix = "#" if next_status == "checkmate" else ""
            san = uci_to_san(cur_board, uci, legal, suffix=suffix)
            cur_board = apply_uci(cur_board, uci)
            fens.append(board_to_fen_pieces(cur_board))

            white_cp = None
            white_mate = None
            if meta["mate"] is not None:
                white_mate = meta["mate"] if stm == "w" else -meta["mate"]
            elif meta["score_cp"] is not None:
                white_cp = meta["score_cp"] if stm == "w" else -meta["score_cp"]

            move_log.append({
                "ply": ply + 1,
                "side": stm,
                "uci": uci,
                "san": san,
                "depth": meta["depth"],
                "white_cp": white_cp,
                "white_mate": white_mate,
                "nps": meta["nps"],
                "time_ms": meta["time_ms"],
            })

            if stm == "b" or next_status != "playing":
                w = move_log[-2] if stm == "b" else move_log[-1]
                b = move_log[-1] if stm == "b" else None
                num = (ply // 2) + 1
                ws = f"{w['san']:<7}"
                bs = f"{b['san']:<7}" if b else ""
                ev = f"M{white_mate}" if white_mate is not None else (f"{white_cp/100:+.2f}" if white_cp is not None else "n/a")
                print(f"  {num:>2}. {ws} {bs} | {ev:>6} | d{w['depth']}/{b['depth'] if b else '-'}", flush=True)

            if next_status != "playing":
                termination = next_status
                next_stm = "b" if stm == "w" else "w"
                result = ("0-1" if next_stm == "w" else "1-0") if next_status == "checkmate" else "1/2-1/2"
                break
    finally:
        nnue.close()
        sf.close()

    elapsed = time.time() - t0
    print(f"RESULT: {result} ({termination}) in {len(moves)} plies ({elapsed:.1f}s)", flush=True)

    # Save PGN
    today = datetime.now().strftime("%Y.%m.%d")
    pgn_lines = [
        f'[Event "FORGED NNUE vs Stockfish 19 ({args.elo} Elo)"]',
        f'[Date "{today}"]',
        f'[White "{white_name}"]',
        f'[Black "{black_name}"]',
        f'[Result "{result}"]',
        f'[Termination "{termination}"]',
        "",
    ]
    pairs = []
    for i in range(0, len(move_log), 2):
        s = f"{i//2 + 1}. {move_log[i]['san']}"
        if i + 1 < len(move_log):
            s += f" {move_log[i+1]['san']}"
        pairs.append(s)
    pgn_lines.append(" ".join(pairs) + f" {result}")
    Path(args.pgn).write_text("\n".join(pgn_lines) + "\n", encoding="utf-8")

    # Save interactive HTML replay
    replay_data = {
        "white": white_name,
        "black": black_name,
        "white_tag": white_tag,
        "black_tag": black_tag,
        "opponent_elo": args.elo,
        "result": result,
        "termination": termination,
        "fens": fens,
        "moves": move_log,
    }
    generate_html_replay(Path(args.replay), replay_data)
    print(f"REPLAY: {args.replay}", flush=True)
    print(f"PGN   : {args.pgn}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
