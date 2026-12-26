"""
Direct local Playwright <-> UCI bridge for playing FORGED NNUE (engine.exe)
against Chess.com's public guest Magnus Carlsen (2882) computer bot.

- Strictly targets https://www.chess.com/play/computer/world-champion-carlsen (guest bot only).
- Stops immediately if any CAPTCHA / Cloudflare / anti-bot gate appears.
- Zero LLM round-trips: engine.exe responds directly over UCI pipes (~0.2-1.5s/move).
"""

from __future__ import annotations

import argparse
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
DEFAULT_URL = "https://www.chess.com/play/computer/world-champion-carlsen"
FILES = "abcdefgh"

START_BOARD: Dict[str, str] = {
    "a1": "wr", "b1": "wn", "c1": "wb", "d1": "wq", "e1": "wk", "f1": "wb", "g1": "wn", "h1": "wr",
    "a2": "wp", "b2": "wp", "c2": "wp", "d2": "wp", "e2": "wp", "f2": "wp", "g2": "wp", "h2": "wp",
    "a7": "bp", "b7": "bp", "c7": "bp", "d7": "bp", "e7": "bp", "f7": "bp", "g7": "bp", "h7": "bp",
    "a8": "br", "b8": "bn", "c8": "bb", "d8": "bq", "e8": "bk", "f8": "bb", "g8": "bn", "h8": "br",
}


def apply_uci(board: Dict[str, str], uci: str) -> Dict[str, str]:
    nxt = dict(board)
    f_sq, t_sq = uci[:2], uci[2:4]
    promo = uci[4].lower() if len(uci) > 4 else None
    pc = nxt.pop(f_sq, None)
    if not pc:
        return nxt
    # En passant capture
    if pc[1] == "p" and f_sq[0] != t_sq[0] and t_sq not in nxt:
        nxt.pop(t_sq[0] + f_sq[1], None)
    # Castling rook move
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


def uci_to_san_simple(board: Dict[str, str], uci: str, legal_moves: List[str]) -> str:
    f_sq, t_sq = uci[:2], uci[2:4]
    promo = uci[4].upper() if len(uci) > 4 else ""
    pc = board.get(f_sq, "")
    if not pc:
        return uci
    is_cap = t_sq in board or (pc[1] == "p" and f_sq[0] != t_sq[0])
    if pc[1] == "k" and abs(FILES.index(t_sq[0]) - FILES.index(f_sq[0])) == 2:
        return "O-O" if t_sq[0] == "g" else "O-O-O"
    if pc[1] == "p":
        s = (f_sq[0] + "x" + t_sq) if is_cap else t_sq
        return s + ("=" + promo if promo else "")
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
    return letter + disambig + ("x" if is_cap else "") + t_sq


class UCIEngine:
    def __init__(self, engine_path: Path, nnue_path: Path, hash_mb: int = 128):
        self.proc = subprocess.Popen(
            [str(engine_path), "--nnue", str(nnue_path)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            bufsize=1,
        )
        self._send("uci")
        self._read_until("uciok")
        self._send(f"setoption name Hash value {hash_mb}")
        self._send("isready")
        self._read_until("readyok")

    def _send(self, line: str) -> None:
        assert self.proc.stdin is not None
        self.proc.stdin.write(line + "\n")
        self.proc.stdin.flush()

    def _read_until(self, token: str) -> List[str]:
        assert self.proc.stdout is not None
        lines = []
        while True:
            raw = self.proc.stdout.readline()
            if not raw:
                raise RuntimeError(f"Engine exited while waiting for {token}")
            line = raw.strip()
            lines.append(line)
            if line == token or line.startswith(token + " "):
                return lines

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

    def bestmove(self, moves: List[str], movetime_ms: int) -> Tuple[str, dict]:
        pos = "position startpos" + (f" moves {' '.join(moves)}" if moves else "")
        self._send(pos)
        self._send(f"go movetime {movetime_ms}")
        assert self.proc.stdout is not None
        meta = {"depth": 0, "score_cp": None, "mate": None, "nodes": 0, "nps": 0, "time_ms": 0, "pv": ""}
        while True:
            raw = self.proc.stdout.readline()
            if not raw:
                raise RuntimeError("Engine exited during search")
            line = raw.strip()
            if line.startswith("info depth "):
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
                        meta["pv"] = " ".join(parts[i + 1 : i + 7])
                        break
            elif line.startswith("bestmove "):
                return line.split()[1], meta

    def close(self) -> None:
        try:
            self._send("quit")
            self.proc.wait(timeout=2)
        except Exception:
            self.proc.kill()


def detect_challenge(page) -> Optional[str]:
    try:
        selectors = [
            'iframe[src*="recaptcha"]',
            'iframe[src*="hcaptcha"]',
            'iframe[src*="turnstile"]',
            '#challenge-form',
            '#cf-challenge-running',
            '.cf-turnstile',
        ]
        for sel in selectors:
            loc = page.locator(sel)
            if loc.count() > 0:
                return f"Anti-bot/CAPTCHA element detected ({sel})"
        txt = (page.locator("body").inner_text(timeout=1500) or "").lower()
        for phrase in ("verify you are human", "checking your browser before accessing", "complete the captcha"):
            if phrase in txt:
                return f"Anti-bot/CAPTCHA prompt detected ('{phrase}')"
    except Exception:
        pass
    return None


def read_board_state(page) -> Tuple[Dict[str, str], bool]:
    """Reads exact piece positions and flip state directly from Chess.com DOM."""
    data = page.evaluate(
        """() => {
            const board = document.querySelector('wc-chess-board, .board');
            if (!board) return null;
            const flipped = board.classList.contains('flipped');
            const pieces = {};
            for (const el of board.querySelectorAll('.piece')) {
                let code = null;
                let sq = null;
                for (const cls of el.classList) {
                    if (/^[wb][pnbrqk]$/.test(cls)) code = cls;
                    const m = cls.match(/^square-([1-8])([1-8])$/);
                    if (m) {
                        const file = 'abcdefgh'[parseInt(m[1], 10) - 1];
                        sq = file + m[2];
                    }
                }
                if (code && sq) pieces[sq] = code;
            }
            return { pieces, flipped };
        }"""
    )
    if not data:
        return {}, False
    return data["pieces"], bool(data["flipped"])


def read_gameover_modal(page) -> Optional[str]:
    try:
        res = page.evaluate(
            """() => {
                const sels = [
                    '.game-over-modal-content',
                    '.modal-game-over-component',
                    '[data-cy="game-over-modal"]',
                    '.game-over-header-component',
                ];
                for (const sel of sels) {
                    const el = document.querySelector(sel);
                    if (el && el.offsetParent !== null) {
                        return (el.innerText || '').trim().replace(/\\s+/g, ' ').slice(0, 160);
                    }
                }
                return null;
            }"""
        )
        return res
    except Exception:
        return None


def dismiss_intro_popups(page) -> None:
    for label in ("Start", "Got it!", "Accept All", "Accept", "I Accept", "No Thanks"):
        try:
            btn = page.get_by_role("button", name=label, exact=True)
            if btn.count() > 0 and btn.first.is_visible():
                btn.first.click(timeout=1500)
                time.sleep(0.35)
        except Exception:
            pass


def start_bot_game_if_needed(page) -> None:
    # Click Play button if bot selection panel is showing
    for _ in range(3):
        dismiss_intro_popups(page)
        pieces, _ = read_board_state(page)
        if len(pieces) == 32:
            # Check if a "Play" button is still gating the game start
            try:
                play_btn = page.locator('button:has-text("Play")')
                if play_btn.count() > 0:
                    for i in range(play_btn.count()):
                        b = play_btn.nth(i)
                        if b.is_visible():
                            t = (b.inner_text() or "").strip().lower()
                            if t in ("play", "play now", "choose"):
                                b.click(timeout=2000)
                                time.sleep(0.8)
                                break
            except Exception:
                pass
        time.sleep(0.4)


def square_center(board_box: dict, sq: str, flipped: bool) -> Tuple[float, float]:
    f = FILES.index(sq[0])
    r = int(sq[1]) - 1
    col = (7 - f) if flipped else f
    row = r if flipped else (7 - r)
    sq_w = board_box["width"] / 8.0
    sq_h = board_box["height"] / 8.0
    return (
        board_box["x"] + (col + 0.5) * sq_w,
        board_box["y"] + (row + 0.5) * sq_h,
    )


def play_move_on_board(page, uci: str, flipped: bool) -> bool:
    board_loc = page.locator("wc-chess-board, .board").first
    box = board_loc.bounding_box()
    if not box:
        return False
    fx, fy = square_center(box, uci[:2], flipped)
    tx, ty = square_center(box, uci[2:4], flipped)

    # Attempt click-to-move first
    page.mouse.click(fx, fy)
    time.sleep(0.08)
    page.mouse.click(tx, ty)

    if len(uci) == 5:
        promo = uci[4].lower()
        color = "b" if flipped else "w"
        time.sleep(0.15)
        for sel in (
            f".promotion-window .promotion-piece.{color}{promo}",
            f".promotion-piece.{color}{promo}",
        ):
            loc = page.locator(sel)
            if loc.count() > 0:
                loc.first.click(timeout=1500)
                break
    return True


def drag_move_on_board(page, uci: str, flipped: bool) -> bool:
    board_loc = page.locator("wc-chess-board, .board").first
    box = board_loc.bounding_box()
    if not box:
        return False
    fx, fy = square_center(box, uci[:2], flipped)
    tx, ty = square_center(box, uci[2:4], flipped)
    page.mouse.move(fx, fy)
    page.mouse.down()
    page.mouse.move(tx, ty, steps=8)
    page.mouse.up()
    if len(uci) == 5:
        promo = uci[4].lower()
        color = "b" if flipped else "w"
        time.sleep(0.15)
        for sel in (
            f".promotion-window .promotion-piece.{color}{promo}",
            f".promotion-piece.{color}{promo}",
        ):
            loc = page.locator(sel)
            if loc.count() > 0:
                loc.first.click(timeout=1500)
                break
    return True


def find_matching_legal_move(
    cur_board: Dict[str, str],
    dom_board: Dict[str, str],
    legal_moves: List[str],
) -> Optional[str]:
    for mv in legal_moves:
        if apply_uci(cur_board, mv) == dom_board:
            return mv
    return None


def write_pgn(out_pgn: Path, san_moves: List[str], result: str, engine_color: str, movetime: int) -> None:
    today = datetime.now().strftime("%Y.%m.%d")
    white = f"FORGED NNUE ({movetime}ms)" if engine_color == "w" else "Magnus Carlsen (2882)"
    black = "Magnus Carlsen (2882)" if engine_color == "w" else f"FORGED NNUE ({movetime}ms)"
    lines = [
        '[Event "FORGED NNUE vs Magnus Carlsen (2882) Bot"]',
        '[Site "https://www.chess.com/play/computer/world-champion-carlsen"]',
        f'[Date "{today}"]',
        f'[White "{white}"]',
        f'[Black "{black}"]',
        f'[Result "{result}"]',
        "",
    ]
    pairs = []
    for i in range(0, len(san_moves), 2):
        s = f"{i // 2 + 1}. {san_moves[i]}"
        if i + 1 < len(san_moves):
            s += f" {san_moves[i + 1]}"
        pairs.append(s)
    lines.append(" ".join(pairs) + f" {result}")
    out_pgn.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default=DEFAULT_URL)
    ap.add_argument("--movetime", type=int, default=600, help="NNUE think time per move in ms")
    ap.add_argument("--hash", type=int, default=128)
    ap.add_argument("--max-plies", type=int, default=200)
    ap.add_argument("--keep-open", type=int, default=12, help="Seconds to leave browser open after game ends")
    args = ap.parse_args()

    if not ENGINE_PATH.exists():
        print(f"ERROR: engine not found at {ENGINE_PATH}", flush=True)
        return 1
    if not NNUE_PATH.exists():
        print(f"ERROR: nnue weights not found at {NNUE_PATH}", flush=True)
        return 1

    from playwright.sync_api import sync_playwright

    engine = UCIEngine(ENGINE_PATH, NNUE_PATH, hash_mb=args.hash)
    out_json = ROOT / "models" / "magnus_live_game.json"
    out_pgn = ROOT / "models" / "magnus_live_game.pgn"
    moves: List[str] = []
    san_moves: List[str] = []
    log_entries: List[dict] = []
    cur_board = dict(START_BOARD)
    result_str = "*"
    engine_color = "w"

    print(f"FORGED NNUE <-> Chess.com Magnus Carlsen (2882) Bridge", flush=True)
    print(f"  engine   : {ENGINE_PATH.name} + {NNUE_PATH.name} ({args.movetime}ms/move)", flush=True)
    print(f"  target   : {args.url}", flush=True)

    try:
        with sync_playwright() as p:
            browser = p.chromium.launch(
                channel="chrome",
                headless=False,
            )
            context = browser.new_context(viewport={"width": 1280, "height": 820})
            page = context.new_page()
            page.goto(args.url, wait_until="domcontentloaded", timeout=45000)
            time.sleep(2.5)

            gate = detect_challenge(page)
            if gate:
                print(f"BLOCKED: {gate}. Stopping without bypassing.", flush=True)
                time.sleep(5)
                browser.close()
                return 2

            start_bot_game_if_needed(page)

            # Wait for board pieces to appear
            dom_board, flipped = {}, False
            for _ in range(30):
                gate = detect_challenge(page)
                if gate:
                    print(f"BLOCKED: {gate}. Stopping without bypassing.", flush=True)
                    browser.close()
                    return 2
                dom_board, flipped = read_board_state(page)
                if len(dom_board) >= 30:
                    break
                time.sleep(0.5)

            if not dom_board:
                print("ERROR: Could not detect Chess.com board.", flush=True)
                browser.close()
                return 3

            engine_color = "b" if flipped else "w"
            print(f"  started  : FORGED NNUE plays {'WHITE' if engine_color == 'w' else 'BLACK'}", flush=True)

            # If we somehow joined with Black to move already, catch first move
            for _ply_loop in range(args.max_plies):
                gate = detect_challenge(page)
                if gate:
                    print(f"BLOCKED: {gate}. Stopping without bypassing.", flush=True)
                    break

                stm = "w" if len(moves) % 2 == 0 else "b"
                legal, status = engine.legal_and_status(moves)
                if status != "playing":
                    if status == "checkmate":
                        result_str = "0-1" if stm == "w" else "1-0"
                    else:
                        result_str = "1/2-1/2"
                    print(f"GAME OVER ({status}): {result_str}", flush=True)
                    break

                modal = read_gameover_modal(page)
                if modal:
                    print(f"GAME OVER (Chess.com): {modal}", flush=True)
                    if "you won" in modal.lower() or "white won" in modal.lower():
                        result_str = "1-0" if engine_color == "w" else "0-1"
                    elif "won" in modal.lower():
                        result_str = "0-1" if engine_color == "w" else "1-0"
                    elif "draw" in modal.lower() or "stalemate" in modal.lower():
                        result_str = "1/2-1/2"
                    break

                if stm == engine_color:
                    best, meta = engine.bestmove(moves, args.movetime)
                    if best not in legal:
                        print(f"ERROR: engine returned illegal move {best}", flush=True)
                        break
                    san = uci_to_san_simple(cur_board, best, legal)
                    expected_board = apply_uci(cur_board, best)

                    # Click-to-move; verify it registers, retry once with drag
                    ok = play_move_on_board(page, best, flipped)
                    registered = False
                    for attempt in range(2):
                        deadline = time.time() + 1.4
                        while time.time() < deadline:
                            time.sleep(0.1)
                            db, _ = read_board_state(page)
                            if db == expected_board:
                                registered = True
                                break
                            # Bot might reply instantaneously! Check if db matches expected_board + any black reply
                            if db and db != cur_board:
                                registered = True
                                break
                        if registered or not ok:
                            break
                        drag_move_on_board(page, best, flipped)

                    if not registered:
                        print(f"ERROR: move {best} did not register on Chess.com board.", flush=True)
                        break

                    cur_board = expected_board
                    moves.append(best)
                    san_moves.append(san)
                    score_str = f"M{meta['mate']}" if meta["mate"] is not None else (
                        f"{meta['score_cp']/100:+.2f}" if meta["score_cp"] is not None else "n/a"
                    )
                    move_num = (len(moves) + 1) // 2
                    print(
                        f"  {move_num:>2}. {san:<7} ({best}) | {score_str:>6} | d{meta['depth']:<2} "
                        f"| {meta['nps']/1e6:.2f}M nps | {meta['time_ms']}ms",
                        flush=True,
                    )
                    log_entries.append({"ply": len(moves), "side": stm, "uci": best, "san": san, **meta})
                else:
                    # Wait for Magnus bot's reply to appear on DOM
                    found = None
                    wait_deadline = time.time() + 25.0
                    while time.time() < wait_deadline:
                        db, _ = read_board_state(page)
                        if db and db != cur_board:
                            mv = find_matching_legal_move(cur_board, db, legal)
                            if mv:
                                found = mv
                                break
                        modal = read_gameover_modal(page)
                        if modal:
                            print(f"GAME OVER (Chess.com): {modal}", flush=True)
                            break
                        time.sleep(0.15)

                    if not found:
                        if read_gameover_modal(page):
                            break
                        print("ERROR: timed out waiting for Magnus bot move.", flush=True)
                        break

                    san = uci_to_san_simple(cur_board, found, legal)
                    cur_board = apply_uci(cur_board, found)
                    moves.append(found)
                    san_moves.append(san)
                    move_num = len(moves) // 2
                    print(f"      ...{move_num}. {san:<7} ({found})  [Magnus]", flush=True)
                    log_entries.append({"ply": len(moves), "side": stm, "uci": found, "san": san})

                write_pgn(out_pgn, san_moves, result_str, engine_color, args.movetime)

            # Save final artifacts
            write_pgn(out_pgn, san_moves, result_str, engine_color, args.movetime)
            out_json.write_text(
                json.dumps(
                    {
                        "url": args.url,
                        "engine_color": engine_color,
                        "movetime_ms": args.movetime,
                        "result": result_str,
                        "plies": len(moves),
                        "moves": moves,
                        "san_moves": san_moves,
                        "log": log_entries,
                    },
                    indent=2,
                ),
                encoding="utf-8",
            )
            print(f"\nSaved PGN : {out_pgn}", flush=True)
            print(f"Saved JSON: {out_json}", flush=True)

            if args.keep_open > 0:
                print(f"Keeping Chrome open for {args.keep_open}s so you can inspect the final board...", flush=True)
                time.sleep(args.keep_open)
            browser.close()
    finally:
        engine.close()

    return 0


if __name__ == "__main__":
    sys.exit(main())
