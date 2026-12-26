/* FORGED Chess AI — Client Application (zero external deps) */
(() => {
  "use strict";

  const STARTPOS_FEN = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
  const FILES = "abcdefgh";
  const PIECE_VALUES = { p: 1, n: 3, b: 3, r: 5, q: 9, k: 0 };
  const STARTING_COUNTS = { p: 8, n: 2, b: 2, r: 2, q: 1 };

  // Crisp inline Staunton-style SVG pieces (45x45 viewBox)
  // White: warm ivory (#F5EFE2) with dark slate ink (#1B1E22)
  // Black: deep obsidian (#202327) with subtle warm pewter highlights (#D6CEBE)
  const W_FILL = "#F5EFE2";
  const W_STROKE = "#1C1F23";
  const B_FILL = "#202327";
  const B_STROKE = "#101214";
  const B_HI = "#CFC6B6";

  const PIECE_SVGS = {
    wK: `<svg viewBox="0 0 45 45" xmlns="http://www.w3.org/2000/svg"><g fill="none" fill-rule="evenodd" stroke="${W_STROKE}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M22.5 11.6V6M20 8h5" stroke-linejoin="miter"/><path d="M22.5 25s4.5-7.5 3-10.5c0 0-1-2.5-3-2.5s-3 2.5-3 2.5c-1.5 3 3 10.5 3 10.5" fill="${W_FILL}" stroke-linecap="butt" stroke-linejoin="miter"/><path d="M11.5 37c5.5 3.5 15.5 3.5 21 0v-7s9-4.5 6-10.5c-4-6.5-13.5-3.5-16 4V27v-3.5c-3.5-7.5-13-10.5-16-4-3 6 5 10 5 10V37z" fill="${W_FILL}"/><path d="M11.5 30c5.5-3 15.5-3 21 0m-21 3.5c5.5-3 15.5-3 21 0m-21 3.5c5.5-3 15.5-3 21 0"/></g></svg>`,
    wQ: `<svg viewBox="0 0 45 45" xmlns="http://www.w3.org/2000/svg"><g fill="${W_FILL}" fill-rule="evenodd" stroke="${W_STROKE}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><circle cx="6" cy="12" r="2.2"/><circle cx="14" cy="9" r="2.2"/><circle cx="22.5" cy="8" r="2.2"/><circle cx="31" cy="9" r="2.2"/><circle cx="39" cy="12" r="2.2"/><path d="M9 26c8.5-1.5 21-1.5 27 0l2-12-7 11V11l-5.5 13.5-3-15-3 15-5.5-14V25L7 14l2 12z" stroke-linecap="butt"/><path d="M9 26c0 2 1.5 2 2.5 4 1 1.5 1 1 .5 3.5-1.5 1-1.5 2.5-1.5 2.5-1.5 1.5.5 2.5.5 2.5 6.5 1 16.5 1 23 0 0 0 1.5-1 0-2.5 0 0 .5-1.5-1-2.5-.5-2.5-.5-2 .5-3.5 1-2 2.5-2 2.5-4-8.5-1.5-18.5-1.5-27 0z"/><path d="M11.5 30c3.5-1 18.5-1 22 0M12 33.5c6-1 15-1 21 0" fill="none"/></g></svg>`,
    wR: `<svg viewBox="0 0 45 45" xmlns="http://www.w3.org/2000/svg"><g fill="${W_FILL}" fill-rule="evenodd" stroke="${W_STROKE}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M9 39h27v-3H9v3zm3-3v-4h21v4H12zm-1-22V9h4v2h5V9h5v2h5V9h4v5" stroke-linecap="butt"/><path d="M34 14l-3 3H14l-3-3"/><path d="M31 17v12.5H14V17" stroke-linecap="butt" stroke-linejoin="miter"/><path d="M31 29.5l1.5 2.5h-20l1.5-2.5"/><path d="M11 14h23" fill="none" stroke-linejoin="miter"/></g></svg>`,
    wB: `<svg viewBox="0 0 45 45" xmlns="http://www.w3.org/2000/svg"><g fill="none" fill-rule="evenodd" stroke="${W_STROKE}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><g fill="${W_FILL}" stroke-linecap="butt"><path d="M9 36c3.4-1 10.1.4 13.5-2 3.4 2.4 10.1 1 13.5 2 0 0 1.6.5 3 2-.7 1-1.6 1-3 .5-3.4-1-10.1.5-13.5-1-3.4 1.5-10.1 0-13.5 1-1.4.5-2.3.5-3-.5 1.4-1.9 3-2 3-2z"/><path d="M15 32c2.5 2.5 12.5 2.5 15 0 .5-1.5 0-2 0-2 0-2.5-2.5-4-2.5-4 5.5-1.5 6-11.5-5-15.5-11 4-10.5 14-5 15.5 0 0-2.5 1.5-2.5 4 0 0-.5.5 0 2z"/><circle cx="22.5" cy="8" r="2.5"/></g><path d="M17.5 26h10M15 30h15m-7.5-14.5v5M20 18h5" stroke-linejoin="miter"/></g></svg>`,
    wN: `<svg viewBox="0 0 45 45" xmlns="http://www.w3.org/2000/svg"><g fill="none" fill-rule="evenodd" stroke="${W_STROKE}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M22 10c10.5 1 16.5 8 16 29H15c0-9 10-6.5 8-21" fill="${W_FILL}"/><path d="M24 18c.38 2.91-5.55 7.37-8 9-3 2-2.82 4.34-5 4-1.04-.94 1.41-3.04 0-3-1 0 .19 1.23-1 2-1 0-4 1-4-4 0-2 6-12 6-12s1.89-1.9 2-3.5c-.73-.99-.5-2-.5-3 1-1 3 2.5 3 2.5h2s.78-1.99 2.5-3c1 0 1 3 1 3" fill="${W_FILL}"/><circle cx="9.5" cy="25.5" r=".6" fill="${W_STROKE}"/><path d="M14.93 15.77c-.42 1.43-.91 1.48-1.09 1.43-.17-.05-.31-.78.11-2.21.42-1.43.91-1.48 1.09-1.43.17.05.31.78-.11 2.21z" fill="${W_STROKE}"/></g></svg>`,
    wP: `<svg viewBox="0 0 45 45" xmlns="http://www.w3.org/2000/svg"><path d="M22.5 9c-2.21 0-4 1.79-4 4 0 .89.29 1.71.78 2.38C17.33 16.5 16 18.59 16 21c0 2.03.94 3.84 2.41 5.03-3 1.06-7.41 5.55-7.41 13.47h23c0-7.92-4.41-12.41-7.41-13.47 1.47-1.19 2.41-3 2.41-5.03 0-2.41-1.33-4.5-3.28-5.62.49-.67.78-1.49.78-2.38 0-2.21-1.79-4-4-4z" fill="${W_FILL}" stroke="${W_STROKE}" stroke-width="1.5" stroke-linecap="round"/></svg>`,

    bK: `<svg viewBox="0 0 45 45" xmlns="http://www.w3.org/2000/svg"><g fill="none" fill-rule="evenodd" stroke="${B_STROKE}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M22.5 11.6V6M20 8h5" stroke="${B_HI}" stroke-width="1.7" stroke-linejoin="miter"/><path d="M22.5 25s4.5-7.5 3-10.5c0 0-1-2.5-3-2.5s-3 2.5-3 2.5c-1.5 3 3 10.5 3 10.5" fill="${B_FILL}" stroke="${B_HI}" stroke-width="1.2" stroke-linecap="butt"/><path d="M11.5 37c5.5 3.5 15.5 3.5 21 0v-7s9-4.5 6-10.5c-4-6.5-13.5-3.5-16 4V27v-3.5c-3.5-7.5-13-10.5-16-4-3 6 5 10 5 10V37z" fill="${B_FILL}" stroke="${B_HI}" stroke-width="1.15"/><path d="M11.5 30c5.5-3 15.5-3 21 0m-21 3.5c5.5-3 15.5-3 21 0m-21 3.5c5.5-3 15.5-3 21 0" stroke="${B_HI}" stroke-width="1.2"/></g></svg>`,
    bQ: `<svg viewBox="0 0 45 45" xmlns="http://www.w3.org/2000/svg"><g fill="${B_FILL}" fill-rule="evenodd" stroke="${B_HI}" stroke-width="1.15" stroke-linecap="round" stroke-linejoin="round"><circle cx="6" cy="12" r="2.2"/><circle cx="14" cy="9" r="2.2"/><circle cx="22.5" cy="8" r="2.2"/><circle cx="31" cy="9" r="2.2"/><circle cx="39" cy="12" r="2.2"/><path d="M9 26c8.5-1.5 21-1.5 27 0l2-12-7 11V11l-5.5 13.5-3-15-3 15-5.5-14V25L7 14l2 12z" stroke-linecap="butt"/><path d="M9 26c0 2 1.5 2 2.5 4 1 1.5 1 1 .5 3.5-1.5 1-1.5 2.5-1.5 2.5-1.5 1.5.5 2.5.5 2.5 6.5 1 16.5 1 23 0 0 0 1.5-1 0-2.5 0 0 .5-1.5-1-2.5-.5-2.5-.5-2 .5-3.5 1-2 2.5-2 2.5-4-8.5-1.5-18.5-1.5-27 0z"/><path d="M11 29a35 35 1 0 1 23 0M12.5 31.5h20M11.5 34.5a35 35 1 0 0 22 0M10.5 37.5a35 35 1 0 0 24 0" fill="none" stroke="${B_HI}" stroke-width="1.15"/></g></svg>`,
    bR: `<svg viewBox="0 0 45 45" xmlns="http://www.w3.org/2000/svg"><g fill="${B_FILL}" fill-rule="evenodd" stroke="${B_HI}" stroke-width="1.15" stroke-linecap="round" stroke-linejoin="round"><path d="M9 39h27v-3H9v3zm3.5-7l1.5-2.5h17l1.5 2.5h-20zm-.5 4v-4h21v4H12z" stroke-linecap="butt"/><path d="M14 29.5v-13h17v13H14z" stroke-linecap="butt" stroke-linejoin="miter"/><path d="M14 16.5L11 14h23l-3 2.5H14zM11 14V9h4v2h5V9h5v2h5V9h4v5H11z" stroke-linecap="butt"/><path d="M12 35.5h21M13 31.5h19M14 29.5h17M14 16.5h17M11 14h23" fill="none" stroke="${B_HI}" stroke-width="1.15" stroke-linejoin="miter"/></g></svg>`,
    bB: `<svg viewBox="0 0 45 45" xmlns="http://www.w3.org/2000/svg"><g fill="none" fill-rule="evenodd" stroke="${B_HI}" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"><g fill="${B_FILL}" stroke-linecap="butt"><path d="M9 36c3.4-1 10.1.4 13.5-2 3.4 2.4 10.1 1 13.5 2 0 0 1.6.5 3 2-.7 1-1.6 1-3 .5-3.4-1-10.1.5-13.5-1-3.4 1.5-10.1 0-13.5 1-1.4.5-2.3.5-3-.5 1.4-1.9 3-2 3-2z"/><path d="M15 32c2.5 2.5 12.5 2.5 15 0 .5-1.5 0-2 0-2 0-2.5-2.5-4-2.5-4 5.5-1.5 6-11.5-5-15.5-11 4-10.5 14-5 15.5 0 0-2.5 1.5-2.5 4 0 0-.5.5 0 2z"/><circle cx="22.5" cy="8" r="2.5"/></g><path d="M17.5 26h10M15 30h15m-7.5-14.5v5M20 18h5" stroke="${B_HI}" stroke-width="1.3" stroke-linejoin="miter"/></g></svg>`,
    bN: `<svg viewBox="0 0 45 45" xmlns="http://www.w3.org/2000/svg"><g fill="none" fill-rule="evenodd" stroke="${B_HI}" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"><path d="M22 10c10.5 1 16.5 8 16 29H15c0-9 10-6.5 8-21" fill="${B_FILL}"/><path d="M24 18c.38 2.91-5.55 7.37-8 9-3 2-2.82 4.34-5 4-1.04-.94 1.41-3.04 0-3-1 0 .19 1.23-1 2-1 0-4 1-4-4 0-2 6-12 6-12s1.89-1.9 2-3.5c-.73-.99-.5-2-.5-3 1-1 3 2.5 3 2.5h2s.78-1.99 2.5-3c1 0 1 3 1 3" fill="${B_FILL}"/><circle cx="9.5" cy="25.5" r=".7" fill="${B_HI}"/><path d="M14.93 15.77c-.42 1.43-.91 1.48-1.09 1.43-.17-.05-.31-.78.11-2.21.42-1.43.91-1.48 1.09-1.43.17.05.31.78-.11 2.21z" fill="${B_HI}" stroke="none"/><path d="M24.55 10.4l-.45 1.45.5.15c3.15 1 5.65 2.49 7.9 6.75S35.75 29.06 35.25 39l-.05.5h2.25l.05-.5c.5-10.06-.88-16.85-3.25-21.34-2.37-4.49-5.79-6.64-9.19-7.16l-.51-.1z" fill="${B_HI}" stroke="none"/></g></svg>`,
    bP: `<svg viewBox="0 0 45 45" xmlns="http://www.w3.org/2000/svg"><path d="M22.5 9c-2.21 0-4 1.79-4 4 0 .89.29 1.71.78 2.38C17.33 16.5 16 18.59 16 21c0 2.03.94 3.84 2.41 5.03-3 1.06-7.41 5.55-7.41 13.47h23c0-7.92-4.41-12.41-7.41-13.47 1.47-1.19 2.41-3 2.41-5.03 0-2.41-1.33-4.5-3.28-5.62.49-.67.78-1.49.78-2.38 0-2.21-1.79-4-4-4z" fill="${B_FILL}" stroke="${B_HI}" stroke-width="1.25" stroke-linecap="round"/></svg>`,
  };

  // --- Pure client-side board utilities (for instant render, SAN, captured pieces, PV) ---
  function fenToBoard(fen) {
    const grid = Array.from({ length: 8 }, () => Array(8).fill(null));
    const parts = (fen || STARTPOS_FEN).split(" ");
    const ranks = parts[0].split("/");
    for (let r = 0; r < 8; r++) {
      let c = 0;
      for (const ch of ranks[r]) {
        if (ch >= "1" && ch <= "8") {
          c += Number(ch);
        } else {
          const color = ch === ch.toUpperCase() ? "w" : "b";
          grid[r][c] = color + ch.toUpperCase();
          c++;
        }
      }
    }
    return grid;
  }

  function cloneBoard(board) {
    return board.map((row) => row.slice());
  }

  function sqToRC(sq) {
    const file = FILES.indexOf(sq[0]);
    const rank = Number(sq[1]);
    return [8 - rank, file];
  }

  function rcToSq(r, c) {
    return FILES[c] + String(8 - r);
  }

  function applyUciToBoard(board, uci) {
    const next = cloneBoard(board);
    const [r1, c1] = sqToRC(uci.slice(0, 2));
    const [r2, c2] = sqToRC(uci.slice(2, 4));
    const promo = uci.length > 4 ? uci[4].toUpperCase() : null;
    const piece = next[r1][c1];
    let captured = next[r2][c2];
    let isCastle = false;
    let isEP = false;

    if (piece && piece[1] === "P" && c1 !== c2 && !captured) {
      // En passant capture
      isEP = true;
      captured = next[r1][c2];
      next[r1][c2] = null;
    }

    if (piece && piece[1] === "K" && Math.abs(c2 - c1) === 2) {
      isCastle = true;
      if (c2 === 6) {
        next[r1][5] = next[r1][7];
        next[r1][7] = null;
      } else if (c2 === 2) {
        next[r1][3] = next[r1][0];
        next[r1][0] = null;
      }
    }

    next[r1][c1] = null;
    next[r2][c2] = promo && piece ? piece[0] + promo : piece;
    return { board: next, piece, captured, isCastle, isEP, promo };
  }

  function isKingInCheckOnBoard(board, color) {
    const kingCode = color + "K";
    let kr = -1;
    let kc = -1;
    for (let r = 0; r < 8; r++) {
      for (let c = 0; c < 8; c++) {
        if (board[r][c] === kingCode) {
          kr = r;
          kc = c;
          break;
        }
      }
      if (kr >= 0) break;
    }
    if (kr < 0) return false;
    const opp = color === "w" ? "b" : "w";
    const inside = (r, c) => r >= 0 && r < 8 && c >= 0 && c < 8;

    const pr = opp === "w" ? kr + 1 : kr - 1;
    for (const dc of [-1, 1]) {
      const pc = kc + dc;
      if (inside(pr, pc) && board[pr][pc] === opp + "P") return true;
    }
    for (const [dr, dc] of [[-2,-1],[-2,1],[-1,-2],[-1,2],[1,-2],[1,2],[2,-1],[2,1]]) {
      const nr = kr + dr, nc = kc + dc;
      if (inside(nr, nc) && board[nr][nc] === opp + "N") return true;
    }
    for (let dr = -1; dr <= 1; dr++) {
      for (let dc = -1; dc <= 1; dc++) {
        if (!dr && !dc) continue;
        const nr = kr + dr, nc = kc + dc;
        if (inside(nr, nc) && board[nr][nc] === opp + "K") return true;
      }
    }
    for (const [dr, dc] of [[-1,0],[1,0],[0,-1],[0,1]]) {
      let nr = kr + dr, nc = kc + dc;
      while (inside(nr, nc)) {
        const p = board[nr][nc];
        if (p) {
          if (p[0] === opp && (p[1] === "R" || p[1] === "Q")) return true;
          break;
        }
        nr += dr; nc += dc;
      }
    }
    for (const [dr, dc] of [[-1,-1],[-1,1],[1,-1],[1,1]]) {
      let nr = kr + dr, nc = kc + dc;
      while (inside(nr, nc)) {
        const p = board[nr][nc];
        if (p) {
          if (p[0] === opp && (p[1] === "B" || p[1] === "Q")) return true;
          break;
        }
        nr += dr; nc += dc;
      }
    }
    return false;
  }

  function findKingSquare(board, color) {
    const k = color + "K";
    for (let r = 0; r < 8; r++) {
      for (let c = 0; c < 8; c++) {
        if (board[r][c] === k) return rcToSq(r, c);
      }
    }
    return null;
  }

  function uciToSan(board, uci, legalMoves, opts = {}) {
    const from = uci.slice(0, 2);
    const to = uci.slice(2, 4);
    const [r1, c1] = sqToRC(from);
    const piece = board[r1][c1];
    if (!piece) return uci;

    const applied = applyUciToBoard(board, uci);
    let san = "";

    if (applied.isCastle) {
      san = to[0] === "g" ? "O-O" : "O-O-O";
    } else if (piece[1] === "P") {
      if (applied.captured) {
        san = from[0] + "x" + to;
      } else {
        san = to;
      }
      if (applied.promo) san += "=" + applied.promo;
    } else {
      let disambig = "";
      if (Array.isArray(legalMoves) && legalMoves.length > 0) {
        const others = legalMoves.filter((m) => {
          if (m.slice(0, 2) === from || m.slice(2, 4) !== to) return false;
          const [or, oc] = sqToRC(m.slice(0, 2));
          return board[or][oc] === piece;
        });
        if (others.length > 0) {
          const sameFile = others.some((m) => m[0] === from[0]);
          const sameRank = others.some((m) => m[1] === from[1]);
          if (!sameFile) disambig = from[0];
          else if (!sameRank) disambig = from[1];
          else disambig = from;
        }
      }
      san = piece[1] + disambig + (applied.captured ? "x" : "") + to;
    }

    if (opts.isCheckmate) {
      san += "#";
    } else {
      const opp = piece[0] === "w" ? "b" : "w";
      if (opts.isCheck || isKingInCheckOnBoard(applied.board, opp)) {
        san += "+";
      }
    }
    return san;
  }

  function formatPvLine(board, pvUcis, maxPlies = 10) {
    if (!pvUcis || pvUcis.length === 0) return "—";
    let cur = cloneBoard(board);
    const out = [];
    for (let i = 0; i < Math.min(pvUcis.length, maxPlies); i++) {
      const uci = pvUcis[i];
      if (!uci || uci.length < 4) break;
      out.push(uciToSan(cur, uci));
      cur = applyUciToBoard(cur, uci).board;
    }
    return out.join(" ");
  }

  function computeCaptured(board) {
    const counts = { w: { p: 0, n: 0, b: 0, r: 0, q: 0 }, b: { p: 0, n: 0, b: 0, r: 0, q: 0 } };
    for (let r = 0; r < 8; r++) {
      for (let c = 0; c < 8; c++) {
        const pc = board[r][c];
        if (!pc) continue;
        const t = pc[1].toLowerCase();
        if (t !== "k") counts[pc[0]][t]++;
      }
    }
    const order = ["q", "r", "b", "n", "p"];
    const whiteCaptured = []; // Black pieces captured by White
    const blackCaptured = []; // White pieces captured by Black
    let whiteMat = 0;
    let blackMat = 0;
    for (const t of order) {
      whiteMat += counts.w[t] * PIECE_VALUES[t];
      blackMat += counts.b[t] * PIECE_VALUES[t];
      for (let i = 0; i < Math.max(0, STARTING_COUNTS[t] - counts.b[t]); i++) {
        whiteCaptured.push("b" + t.toUpperCase());
      }
      for (let i = 0; i < Math.max(0, STARTING_COUNTS[t] - counts.w[t]); i++) {
        blackCaptured.push("w" + t.toUpperCase());
      }
    }
    return {
      whiteCaptured,
      blackCaptured,
      diff: whiteMat - blackMat,
    };
  }

  function formatEval(scoreCp, mate) {
    if (mate !== null && mate !== undefined) {
      return (mate > 0 ? "+M" : "-M") + Math.abs(mate);
    }
    if (scoreCp === null || scoreCp === undefined) return "0.0";
    const pawns = scoreCp / 100;
    if (Math.abs(pawns) < 0.05) return "0.0";
    return (pawns > 0 ? "+" : "") + pawns.toFixed(1);
  }

  function evalToBarPercent(scoreCp, mate) {
    if (mate !== null && mate !== undefined) {
      return mate > 0 ? 100 : 0;
    }
    const cp = scoreCp || 0;
    // Smooth logistic mapping (~ +400 cp -> 82%, +800 -> 94%)
    const winProb = 1 / (1 + Math.exp(-cp / 260));
    return Math.max(4, Math.min(96, winProb * 100));
  }

  function formatNumber(n) {
    if (n === null || n === undefined || !Number.isFinite(n)) return "—";
    if (n >= 1_000_000) return (n / 1_000_000).toFixed(2) + "M";
    if (n >= 10_000) return Math.round(n / 1000) + "k";
    return n.toLocaleString();
  }

  function formatBytes(bytes) {
    if (!bytes) return "0 B";
    if (bytes >= 1024 * 1024) return (bytes / (1024 * 1024)).toFixed(2) + " MB";
    return (bytes / 1024).toFixed(0) + " KB";
  }

  // --- Subtle Web Audio API wood-tap sound synthesizer ---
  class SoundEngine {
    constructor() {
      this.ctx = null;
      this.enabled = localStorage.getItem("forged_chess_sound") !== "0";
    }
    unlock() {
      if (!this.enabled) return;
      if (!this.ctx) {
        const AC = window.AudioContext || window.webkitAudioContext;
        if (AC) this.ctx = new AC();
      }
      if (this.ctx && this.ctx.state === "suspended") {
        this.ctx.resume().catch(() => {});
      }
    }
    play(kind) {
      if (!this.enabled) return;
      if (!this.ctx) {
        const AC = window.AudioContext || window.webkitAudioContext;
        if (AC) this.ctx = new AC();
      }
      if (!this.ctx) return;
      if (this.ctx.state === "suspended") {
        this.ctx.resume().then(() => this._emit(kind)).catch(() => {});
        return;
      }
      this._emit(kind);
    }
    _emit(kind) {
      const ctx = this.ctx;
      const now = ctx.currentTime;
      const tone = (freq, endFreq, dur, gainPeak, type = "triangle", delay = 0) => {
        const osc = ctx.createOscillator();
        const gain = ctx.createGain();
        osc.type = type;
        osc.frequency.setValueAtTime(freq, now + delay);
        if (endFreq !== freq) {
          osc.frequency.exponentialRampToValueAtTime(Math.max(40, endFreq), now + delay + dur);
        }
        gain.gain.setValueAtTime(0.0001, now + delay);
        gain.gain.linearRampToValueAtTime(gainPeak, now + delay + 0.006);
        gain.gain.exponentialRampToValueAtTime(0.0001, now + delay + dur);
        osc.connect(gain);
        gain.connect(ctx.destination);
        osc.start(now + delay);
        osc.stop(now + delay + dur + 0.02);
      };

      if (kind === "move") {
        // Warm wooden tap audible on laptop and phone speakers
        tone(320, 145, 0.085, 0.24, "triangle");
        tone(760, 340, 0.032, 0.10, "sine");
      } else if (kind === "capture") {
        tone(360, 110, 0.105, 0.28, "triangle");
        tone(1050, 380, 0.045, 0.12, "square");
      } else if (kind === "castle") {
        tone(310, 140, 0.075, 0.23, "triangle", 0);
        tone(340, 155, 0.075, 0.22, "triangle", 0.09);
        tone(740, 330, 0.028, 0.09, "sine", 0);
        tone(780, 360, 0.028, 0.09, "sine", 0.09);
      } else if (kind === "check") {
        tone(440, 290, 0.16, 0.22, "sine");
        tone(880, 560, 0.11, 0.10, "triangle");
      } else if (kind === "gameover") {
        tone(294, 294, 0.28, 0.18, "sine", 0);
        tone(370, 370, 0.28, 0.16, "sine", 0.09);
        tone(440, 440, 0.42, 0.18, "sine", 0.18);
      }
    }
  }

  // --- DOM references ---
  const el = {
    board: document.getElementById("board"),
    hintArrowLayer: document.getElementById("hint-arrow-layer"),
    animLayer: document.getElementById("move-anim-layer"),
    evalBar: document.getElementById("eval-bar"),
    evalFill: document.getElementById("eval-fill-white"),
    evalTop: document.getElementById("eval-label-top"),
    evalBottom: document.getElementById("eval-label-bottom"),
    statusPill: document.getElementById("engine-status-pill"),
    statusText: document.getElementById("engine-status-text"),
    banner: document.getElementById("banner-alert"),
    bannerText: document.getElementById("banner-alert-text"),
    bannerClose: document.getElementById("banner-alert-dismiss"),
    swatchTop: document.getElementById("swatch-top"),
    swatchBottom: document.getElementById("swatch-bottom"),
    nameTop: document.getElementById("name-top"),
    nameBottom: document.getElementById("name-bottom"),
    turnTop: document.getElementById("turn-top"),
    turnBottom: document.getElementById("turn-bottom"),
    capTop: document.getElementById("captured-top"),
    capBottom: document.getElementById("captured-bottom"),
    deltaTop: document.getElementById("delta-top"),
    deltaBottom: document.getElementById("delta-bottom"),
    promoOverlay: document.getElementById("promo-overlay"),
    promoChoices: document.getElementById("promo-choices"),
    gameOverOverlay: document.getElementById("gameover-overlay"),
    gameOverKicker: document.getElementById("gameover-kicker"),
    gameOverTitle: document.getElementById("gameover-title"),
    gameOverSub: document.getElementById("gameover-sub"),
    btnPlayAgain: document.getElementById("btn-play-again"),
    btnReviewBoard: document.getElementById("btn-review-board"),
    btnNewGame: document.getElementById("btn-new-game"),
    btnUndo: document.getElementById("btn-undo"),
    btnFlip: document.getElementById("btn-flip"),
    btnPause: document.getElementById("btn-pause"),
    btnHint: document.getElementById("btn-hint"),
    btnSound: document.getElementById("btn-sound-top"),
    iconSoundOn: document.getElementById("icon-sound-on"),
    iconSoundOff: document.getElementById("icon-sound-off"),
    btnMaximizeTop: document.getElementById("btn-maximize-top"),
    btnMaximizeTopLabel: document.getElementById("btn-maximize-top-label"),
    btnSideMaximize: document.getElementById("btn-side-maximize"),
    btnSideMaxLabel: document.getElementById("btn-side-max-label"),
    btnSideUndo: document.getElementById("btn-side-undo"),
    btnSideHint: document.getElementById("btn-side-hint"),
    btnSideFlip: document.getElementById("btn-side-flip"),
    btnSidePause: document.getElementById("btn-side-pause"),
    btnSidePauseLabel: document.getElementById("btn-side-pause-label"),
    btnSideNew: document.getElementById("btn-side-new"),
    btnSideSound: document.getElementById("btn-side-sound"),
    iconSideSoundOn: document.getElementById("icon-side-sound-on"),
    iconSideSoundOff: document.getElementById("icon-side-sound-off"),
    railMiniEval: document.getElementById("rail-mini-eval"),
    railMiniDepth: document.getElementById("rail-mini-depth"),
    railMiniTag: document.getElementById("rail-mini-tag"),
    btnEvalNnue: document.getElementById("btn-eval-nnue"),
    btnEvalPesto: document.getElementById("btn-eval-pesto"),
    nnueNote: document.getElementById("nnue-status-note"),
    activeEvalTag: document.getElementById("active-eval-tag"),
    gameStatusBadge: document.getElementById("game-status-badge"),
    statEval: document.getElementById("stat-eval"),
    statDepth: document.getElementById("stat-depth"),
    statNodes: document.getElementById("stat-nodes"),
    statNps: document.getElementById("stat-nps"),
    statTime: document.getElementById("stat-time"),
    statLegal: document.getElementById("stat-legal"),
    statPv: document.getElementById("stat-pv"),
    modelMeta: document.getElementById("model-meta"),
    movesScroll: document.getElementById("moves-scroll"),
    movesEmpty: document.getElementById("moves-empty"),
    movesTable: document.getElementById("moves-table"),
    movesTbody: document.getElementById("moves-tbody"),
    movesPlyBadge: document.getElementById("moves-ply-badge"),
    btnMvFirst: document.getElementById("btn-mv-first"),
    btnMvPrev: document.getElementById("btn-mv-prev"),
    btnMvNext: document.getElementById("btn-mv-next"),
    btnMvLast: document.getElementById("btn-mv-last"),
    btnCopyPgn: document.getElementById("btn-copy-pgn"),
    toast: document.getElementById("toast"),
    modeButtons: Array.from(document.querySelectorAll("#mode-selector .seg-btn")),
    evalButtons: Array.from(document.querySelectorAll("#eval-selector .seg-btn")),
    timeButtons: Array.from(document.querySelectorAll("#time-selector .seg-btn")),
  };

  const sound = new SoundEngine();

  // --- Application state ---
  const state = {
    mode: "white",          // "white" | "black" | "watch"
    flipped: false,
    evaluator: "pesto",     // user choice: "nnue" | "pesto"
    evaluatorInitialized: false,
    activeEvaluator: "PeSTO",
    nnueAvailable: false,
    engineReady: false,
    movetime: 600,
    paused: false,
    maximized: false,

    board: fenToBoard(STARTPOS_FEN),
    moves: [],              // UCI strings
    sanMoves: [],           // SAN strings
    viewPly: null,          // null = live latest move; 0..moves.length = inspecting history
    stm: "w",
    legalMoves: [],
    status: "playing",
    inCheck: false,
    lastMove: null,         // {from, to}
    hintMove: null,         // {from, to}

    evalCp: 0,              // White's perspective
    mate: null,
    telemetry: { depth: 0, nodes: 0, nps: 0, time_ms: 0, pv: [] },

    selectedSq: null,
    pendingPromo: null,     // {from, to}
    thinking: false,
    gameEpoch: 0,
    watchTimer: null,
    statusTimer: null,
    lastServerStatus: null,
    gameOverDismissed: false,
  };

  let toastTimer = null;
  function showToast(msg) {
    el.toast.textContent = msg;
    el.toast.classList.remove("hidden");
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => el.toast.classList.add("hidden"), 2200);
  }

  function showBanner(msg, kind = "error") {
    el.bannerText.textContent = msg;
    el.banner.classList.remove("hidden", "info");
    if (kind === "info") el.banner.classList.add("info");
  }

  function hideBanner() {
    el.banner.classList.add("hidden");
  }

  function updateSoundUI() {
    el.btnSound.setAttribute("aria-pressed", String(sound.enabled));
    el.iconSoundOn.classList.toggle("hidden", !sound.enabled);
    el.iconSoundOff.classList.toggle("hidden", sound.enabled);
    if (el.btnSideSound) {
      el.btnSideSound.setAttribute("aria-pressed", String(sound.enabled));
      el.iconSideSoundOn.classList.toggle("hidden", !sound.enabled);
      el.iconSideSoundOff.classList.toggle("hidden", sound.enabled);
    }
  }

  function applyMaximizeUI() {
    document.body.classList.toggle("board-maximized", state.maximized);
    const label = state.maximized ? "Fit View" : "Maximize";
    const sideLabel = state.maximized ? "Fit" : "Max";
    const toggleBtn = (btn) => {
      if (!btn) return;
      btn.setAttribute("aria-pressed", String(state.maximized));
      btn.setAttribute("aria-label", state.maximized ? "Exit maximized board" : "Maximize chessboard");
      btn.title = state.maximized ? "Exit maximize (F or Esc)" : "Maximize & fit board (F)";
      const exp = btn.querySelector(".icon-expand");
      const cmp = btn.querySelector(".icon-compress");
      if (exp) exp.classList.toggle("hidden", state.maximized);
      if (cmp) cmp.classList.toggle("hidden", !state.maximized);
    };
    toggleBtn(el.btnMaximizeTop);
    toggleBtn(el.btnSideMaximize);
    if (el.btnMaximizeTopLabel) el.btnMaximizeTopLabel.textContent = label;
    if (el.btnSideMaxLabel) el.btnSideMaxLabel.textContent = sideLabel;
  }

  function toggleMaximize(forceVal = null) {
    state.maximized = forceVal !== null ? Boolean(forceVal) : !state.maximized;
    applyMaximizeUI();
  }

  function isViewingHistory() {
    return state.viewPly !== null && state.viewPly < state.moves.length;
  }

  function getDisplayPly() {
    if (state.viewPly === null) return state.moves.length;
    return Math.max(0, Math.min(state.viewPly, state.moves.length));
  }

  function getDisplaySnapshot() {
    const ply = getDisplayPly();
    if (ply === state.moves.length) {
      return {
        ply,
        board: state.board,
        stm: state.stm,
        lastMove: state.lastMove,
        inCheck: state.inCheck,
        live: true,
      };
    }
    const board = replayMovesFromStart(state.moves.slice(0, ply));
    const stm = ply % 2 === 0 ? "w" : "b";
    const lastMove = ply > 0
      ? { from: state.moves[ply - 1].slice(0, 2), to: state.moves[ply - 1].slice(2, 4) }
      : null;
    const inCheck = isKingInCheckOnBoard(board, stm);
    return { ply, board, stm, lastMove, inCheck, live: false };
  }

  function goToPly(targetPly) {
    if (state.moves.length === 0) return;
    const clamped = Math.max(0, Math.min(targetPly, state.moves.length));
    const nextView = clamped >= state.moves.length ? null : clamped;
    if (nextView === state.viewPly) return;
    state.viewPly = nextView;
    state.selectedSq = null;
    state.hintMove = null;
    renderBoard();
    renderPlayerBars();
    renderHistory();
    renderControls();
    renderGameOver();
  }

  function stepHistory(delta) {
    if (state.moves.length === 0) return;
    goToPly(getDisplayPly() + delta);
  }

  function isHumanTurn() {
    if (isViewingHistory()) return false;
    if (state.status !== "playing" || state.thinking || state.pendingPromo) return false;
    if (state.mode === "watch") return false;
    return (state.mode === "white" && state.stm === "w") || (state.mode === "black" && state.stm === "b");
  }

  function isPieceMovable(piece) {
    if (!piece || !isHumanTurn()) return false;
    return piece[0] === state.stm;
  }

  function legalTargetsFor(sq) {
    const out = new Set();
    for (const m of state.legalMoves) {
      if (m.slice(0, 2) === sq) out.add(m.slice(2, 4));
    }
    return out;
  }

  function isPromotionMove(from, to) {
    return state.legalMoves.some((m) => m.slice(0, 2) === from && m.slice(2, 4) === to && m.length === 5);
  }

  function replayMovesFromStart(moves) {
    let b = fenToBoard(STARTPOS_FEN);
    for (const mv of moves) b = applyUciToBoard(b, mv).board;
    return b;
  }

  // --- API helpers ---
  async function apiGet(url) {
    const res = await fetch(url, { cache: "no-store" });
    const data = await res.json();
    if (!res.ok) throw new Error(data.error || `HTTP ${res.status}`);
    return data;
  }

  async function apiPost(url, payload) {
    const res = await fetch(url, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(payload),
      cache: "no-store",
    });
    const data = await res.json();
    if (!res.ok) throw new Error(data.error || `HTTP ${res.status}`);
    return data;
  }

  // --- Board DOM build (64 squares created once, updated fast) ---
  const sqEls = new Map();

  function buildBoardSquares() {
    el.board.innerHTML = "";
    sqEls.clear();
    const ranks = state.flipped ? [0, 1, 2, 3, 4, 5, 6, 7] : [7, 6, 5, 4, 3, 2, 1, 0];
    const files = state.flipped ? [7, 6, 5, 4, 3, 2, 1, 0] : [0, 1, 2, 3, 4, 5, 6, 7];

    ranks.forEach((rankIdx, visualRow) => {
      files.forEach((fileIdx, visualCol) => {
        const sq = FILES[fileIdx] + String(rankIdx + 1);
        const div = document.createElement("div");
        const isLight = (rankIdx + fileIdx) % 2 === 1;
        div.className = "sq " + (isLight ? "light" : "dark");
        div.dataset.sq = sq;
        div.setAttribute("role", "gridcell");
        div.setAttribute("aria-label", sq);

        if (visualCol === 0) {
          const rk = document.createElement("span");
          rk.className = "sq-coord rank";
          rk.textContent = String(rankIdx + 1);
          div.appendChild(rk);
        }
        if (visualRow === 7) {
          const fl = document.createElement("span");
          fl.className = "sq-coord file";
          fl.textContent = FILES[fileIdx];
          div.appendChild(fl);
        }

        el.board.appendChild(div);
        sqEls.set(sq, div);
      });
    });
  }

  function sqToVisualRC(sq) {
    const [r, c] = sqToRC(sq); // r=0 is rank 8
    return state.flipped ? [7 - r, 7 - c] : [r, c];
  }

  function animateMove(from, to, pieceCode) {
    if (!pieceCode || !PIECE_SVGS[pieceCode]) return;
    if (window.matchMedia("(prefers-reduced-motion: reduce)").matches) return;
    const [r1, c1] = sqToVisualRC(from);
    const [r2, c2] = sqToVisualRC(to);
    const node = document.createElement("div");
    node.className = "anim-piece";
    node.innerHTML = PIECE_SVGS[pieceCode];
    node.style.transform = `translate(${c1 * 100}%, ${r1 * 100}%)`;
    el.animLayer.innerHTML = "";
    el.animLayer.appendChild(node);
    // Force layout before moving
    void node.offsetWidth;
    node.style.transform = `translate(${c2 * 100}%, ${r2 * 100}%)`;
    setTimeout(() => {
      if (node.parentNode) node.parentNode.removeChild(node);
    }, 190);
  }

  // --- Full UI Render ---
  function render() {
    renderBoard();
    renderEvalBar();
    renderPlayerBars();
    renderTelemetry();
    renderHistory();
    renderControls();
    renderGameOver();
  }

  function renderBoard() {
    const snap = getDisplaySnapshot();
    const targets = snap.live && state.selectedSq ? legalTargetsFor(state.selectedSq) : new Set();
    const checkSq = snap.inCheck ? findKingSquare(snap.board, snap.stm) : null;

    for (const [sq, div] of sqEls.entries()) {
      div.classList.remove("selected", "last-move", "in-check", "hint-from", "hint-to");
      if (snap.lastMove && (sq === snap.lastMove.from || sq === snap.lastMove.to)) {
        div.classList.add("last-move");
      }
      if (snap.live && state.hintMove) {
        if (sq === state.hintMove.from) div.classList.add("hint-from");
        if (sq === state.hintMove.to) div.classList.add("hint-to");
      }
      if (snap.live && sq === state.selectedSq) div.classList.add("selected");
      if (sq === checkSq) div.classList.add("in-check");

      // Remove old dynamic nodes (piece + legal marker)
      const oldPiece = div.querySelector(".piece");
      if (oldPiece) oldPiece.remove();
      const oldDot = div.querySelector(".legal-dot, .legal-ring");
      if (oldDot) oldDot.remove();

      const [r, c] = sqToRC(sq);
      const piece = snap.board[r][c];
      if (piece && PIECE_SVGS[piece]) {
        const p = document.createElement("div");
        p.className = "piece";
        p.dataset.piece = piece;
        p.innerHTML = PIECE_SVGS[piece];
        div.appendChild(p);
      }

      if (targets.has(sq)) {
        const mark = document.createElement("span");
        mark.className = piece ? "legal-ring" : "legal-dot";
        div.appendChild(mark);
      }
    }
    renderHintArrow(snap.live ? state.hintMove : null);
  }

  function renderHintArrow(hintMove) {
    if (!el.hintArrowLayer) return;
    el.hintArrowLayer.innerHTML = "";
    if (!hintMove || !hintMove.from || !hintMove.to) return;

    const [r1, c1] = sqToVisualRC(hintMove.from);
    const [r2, c2] = sqToVisualRC(hintMove.to);
    const x1 = c1 * 100 + 50;
    const y1 = r1 * 100 + 50;
    const x2 = c2 * 100 + 50;
    const y2 = r2 * 100 + 50;

    const dx = x2 - x1;
    const dy = y2 - y1;
    const len = Math.hypot(dx, dy);
    if (len < 1) return;

    const ux = dx / len;
    const uy = dy / len;
    const px = -uy;
    const py = ux;

    const shaftStart = Math.min(18, len * 0.15);
    const headLen = Math.min(34, len * 0.42);
    const shaftHalf = 9;
    const headHalf = 22;

    const sx = x1 + ux * shaftStart;
    const sy = y1 + uy * shaftStart;
    const tx = x2 - ux * 6;
    const ty = y2 - uy * 6;
    const bx = tx - ux * headLen;
    const by = ty - uy * headLen;

    const points = [
      `${sx + px * shaftHalf},${sy + py * shaftHalf}`,
      `${bx + px * shaftHalf},${by + py * shaftHalf}`,
      `${bx + px * headHalf},${by + py * headHalf}`,
      `${tx},${ty}`,
      `${bx - px * headHalf},${by - py * headHalf}`,
      `${bx - px * shaftHalf},${by - py * shaftHalf}`,
      `${sx - px * shaftHalf},${sy - py * shaftHalf}`,
    ].join(" ");

    const svgNS = "http://www.w3.org/2000/svg";
    const arrow = document.createElementNS(svgNS, "polygon");
    arrow.setAttribute("points", points);
    arrow.setAttribute("fill", "rgba(230, 194, 117, 0.88)");
    arrow.setAttribute("stroke", "rgba(26, 20, 8, 0.72)");
    arrow.setAttribute("stroke-width", "3");
    arrow.setAttribute("stroke-linejoin", "round");
    el.hintArrowLayer.appendChild(arrow);
  }

  function renderEvalBar() {
    const pct = evalToBarPercent(state.evalCp, state.mate);
    el.evalFill.style.height = pct.toFixed(1) + "%";
    el.evalBar.classList.toggle("flipped", state.flipped);

    const text = formatEval(state.evalCp, state.mate);
    const whiteWinning = state.mate !== null ? state.mate > 0 : (state.evalCp || 0) >= 0;
    if (!state.flipped) {
      el.evalBottom.textContent = whiteWinning ? text : "";
      el.evalTop.textContent = !whiteWinning ? text : "";
    } else {
      el.evalTop.textContent = whiteWinning ? text : "";
      el.evalBottom.textContent = !whiteWinning ? text : "";
    }
  }

  function renderCapturedInto(container, deltaEl, pieces, diff) {
    container.innerHTML = "";
    for (const code of pieces) {
      const span = document.createElement("span");
      span.className = "cap-piece";
      span.innerHTML = PIECE_SVGS[code];
      container.appendChild(span);
    }
    deltaEl.textContent = diff > 0 ? `+${diff}` : "";
  }

  function renderPlayerBars() {
    const topColor = state.flipped ? "w" : "b";
    const botColor = state.flipped ? "b" : "w";

    el.swatchTop.className = "color-swatch " + (topColor === "w" ? "white" : "black");
    el.swatchBottom.className = "color-swatch " + (botColor === "w" ? "white" : "black");

    const engineLabel = state.activeEvaluator === "NNUE" ? "NNUE Engine" : "PeSTO Engine";
    const labelFor = (color) => {
      const sideName = color === "w" ? "White" : "Black";
      if (state.mode === "watch") return `${engineLabel} (${sideName})`;
      if (state.mode === "white") return color === "w" ? `You (${sideName})` : `${engineLabel} (${sideName})`;
      return color === "b" ? `You (${sideName})` : `${engineLabel} (${sideName})`;
    };

    el.nameTop.textContent = labelFor(topColor);
    el.nameBottom.textContent = labelFor(botColor);

    const snap = getDisplaySnapshot();
    const setTurnChip = (chip, color) => {
      if (!snap.live) {
        if (snap.stm !== color) {
          chip.classList.add("hidden");
          return;
        }
        chip.classList.remove("hidden", "thinking");
        chip.textContent = snap.ply === 0 ? "Start" : `Move ${Math.ceil(snap.ply / 2)}`;
        return;
      }
      if (state.status !== "playing" || state.stm !== color) {
        chip.classList.add("hidden");
        return;
      }
      chip.classList.remove("hidden", "thinking");
      if (state.thinking) {
        chip.textContent = "Thinking...";
        chip.classList.add("thinking");
      } else if (state.mode === "watch") {
        chip.textContent = state.paused ? "Paused" : "Ready";
      } else if ((state.mode === "white" && color === "w") || (state.mode === "black" && color === "b")) {
        chip.textContent = "Your move";
      } else {
        chip.textContent = "Waiting";
      }
    };

    setTurnChip(el.turnTop, topColor);
    setTurnChip(el.turnBottom, botColor);

    const cap = computeCaptured(snap.board);
    renderCapturedInto(
      el.capTop,
      el.deltaTop,
      topColor === "w" ? cap.whiteCaptured : cap.blackCaptured,
      topColor === "w" ? cap.diff : -cap.diff
    );
    renderCapturedInto(
      el.capBottom,
      el.deltaBottom,
      botColor === "w" ? cap.whiteCaptured : cap.blackCaptured,
      botColor === "w" ? cap.diff : -cap.diff
    );
  }

  function renderTelemetry() {
    const evalStr = formatEval(state.evalCp, state.mate);
    el.statEval.textContent = evalStr;
    el.statDepth.textContent = state.telemetry.depth > 0 ? String(state.telemetry.depth) : "—";
    el.statNodes.textContent = state.telemetry.nodes > 0 ? formatNumber(state.telemetry.nodes) : "—";
    el.statNps.textContent = state.telemetry.nps > 0 ? formatNumber(state.telemetry.nps) : "—";
    el.statTime.textContent = state.telemetry.time_ms > 0 ? `${state.telemetry.time_ms} ms` : "—";
    el.statLegal.textContent = String(state.legalMoves.length);

    const isNnue = state.activeEvaluator === "NNUE";
    el.activeEvalTag.textContent = isNnue ? "NNUE" : "PeSTO";
    el.activeEvalTag.classList.toggle("nnue", isNnue);

    if (el.railMiniEval) el.railMiniEval.textContent = evalStr;
    if (el.railMiniDepth) el.railMiniDepth.textContent = state.telemetry.depth > 0 ? `d${state.telemetry.depth}` : "d—";
    if (el.railMiniTag) {
      el.railMiniTag.textContent = isNnue ? "NNUE" : "PeSTO";
      el.railMiniTag.classList.toggle("nnue", isNnue);
    }

    if (state.telemetry.pv && state.telemetry.pv.length > 0) {
      // Display PV relative to position before the engine's last move
      const pvStartBoard = state.moves.length > 0
        ? replayMovesFromStart(state.moves.slice(0, -1))
        : fenToBoard(STARTPOS_FEN);
      // If first PV move matches the last played move, render from pvStartBoard; else from current board
      const baseBoard = (state.moves.length > 0 && state.telemetry.pv[0] === state.moves[state.moves.length - 1])
        ? pvStartBoard
        : state.board;
      el.statPv.textContent = formatPvLine(baseBoard, state.telemetry.pv, 10);
    } else {
      el.statPv.textContent = state.moves.length === 0 ? "Make a move to begin search." : "—";
    }
  }

  function renderHistory() {
    const total = state.sanMoves.length;
    const ply = getDisplayPly();
    const viewing = isViewingHistory();

    if (el.movesPlyBadge) {
      if (viewing) {
        el.movesPlyBadge.textContent = ply === 0 ? `Start / ${total}` : `${ply} / ${total}`;
        el.movesPlyBadge.classList.remove("hidden");
      } else {
        el.movesPlyBadge.classList.add("hidden");
      }
    }
    if (el.btnMvFirst) el.btnMvFirst.disabled = total === 0 || ply <= 0;
    if (el.btnMvPrev) el.btnMvPrev.disabled = total === 0 || ply <= 0;
    if (el.btnMvNext) el.btnMvNext.disabled = total === 0 || ply >= total;
    if (el.btnMvLast) el.btnMvLast.disabled = total === 0 || ply >= total;

    if (total === 0) {
      el.movesEmpty.classList.remove("hidden");
      el.movesTable.classList.add("hidden");
      el.movesTbody.innerHTML = "";
      return;
    }
    el.movesEmpty.classList.add("hidden");
    el.movesTable.classList.remove("hidden");
    el.movesTbody.innerHTML = "";

    const lastIdx = total - 1;
    const viewIdx = ply - 1;
    let activeCell = null;

    const makeMoveCell = (idx) => {
      const td = document.createElement("td");
      td.className = "mv-cell";
      if (idx >= total) return td;
      const movePly = idx + 1;
      td.textContent = state.sanMoves[idx];
      td.dataset.ply = String(movePly);
      td.classList.add("clickable");
      td.setAttribute("role", "button");
      td.setAttribute("tabindex", "0");
      td.setAttribute("title", `Go to move ${Math.floor(idx / 2) + 1}${idx % 2 === 0 ? "." : "..."} ${state.sanMoves[idx]}`);
      if (viewing && idx === viewIdx) {
        td.classList.add("viewing");
        activeCell = td;
      } else if (!viewing && idx === lastIdx) {
        td.classList.add("latest");
        activeCell = td;
      }
      return td;
    };

    for (let i = 0; i < total; i += 2) {
      const tr = document.createElement("tr");
      const tdNum = document.createElement("td");
      tdNum.className = "mv-num";
      tdNum.textContent = `${i / 2 + 1}.`;

      tr.appendChild(tdNum);
      tr.appendChild(makeMoveCell(i));
      tr.appendChild(makeMoveCell(i + 1));
      el.movesTbody.appendChild(tr);
    }

    if (activeCell && el.movesScroll) {
      // Scroll ONLY inside .moves-scroll — never use scrollIntoView(), which
      // scrolls the entire mobile viewport down and pushes the board off-screen.
      const container = el.movesScroll;
      const cRect = container.getBoundingClientRect();
      const aRect = activeCell.getBoundingClientRect();
      const relTop = aRect.top - cRect.top + container.scrollTop;
      const relBottom = relTop + aRect.height;
      if (relTop < container.scrollTop) {
        container.scrollTop = relTop;
      } else if (relBottom > container.scrollTop + container.clientHeight) {
        container.scrollTop = relBottom - container.clientHeight;
      }
    } else if (ply === 0 && el.movesScroll) {
      el.movesScroll.scrollTop = 0;
    }
  }

  function renderControls() {
    el.modeButtons.forEach((b) => b.classList.toggle("active", b.dataset.mode === state.mode));
    el.evalButtons.forEach((b) => b.classList.toggle("active", b.dataset.eval === state.evaluator));
    el.timeButtons.forEach((b) => b.classList.toggle("active", Number(b.dataset.time) === state.movetime));

    el.btnEvalNnue.disabled = !state.nnueAvailable;
    el.btnEvalNnue.title = state.nnueAvailable
      ? "Use trained dual-perspective NNUE weights (models/nnue.bin)"
      : "models/nnue.bin not ready yet — using PeSTO baseline until training finishes";

    el.btnUndo.disabled = state.moves.length === 0 || !state.engineReady;
    el.btnPause.classList.toggle("hidden", state.mode !== "watch");
    el.btnPause.textContent = state.paused ? "Resume" : "Pause";
    el.btnHint.classList.toggle("hidden", state.mode === "watch");
    el.btnHint.disabled = !isHumanTurn() || !state.engineReady;

    if (el.btnSideUndo) el.btnSideUndo.disabled = el.btnUndo.disabled;
    if (el.btnSidePause) {
      el.btnSidePause.classList.toggle("hidden", state.mode !== "watch");
      el.btnSidePauseLabel.textContent = state.paused ? "Play" : "Pause";
    }
    if (el.btnSideHint) {
      el.btnSideHint.classList.toggle("hidden", state.mode === "watch");
      el.btnSideHint.disabled = el.btnHint.disabled;
    }

    const statusMap = {
      playing: state.thinking ? "Searching" : "In Play",
      checkmate: "Checkmate",
      stalemate: "Draw",
      draw_50: "Draw (50-Move)",
      draw_rep: "Draw (Repetition)",
      draw_material: "Draw (Material)",
    };
    el.gameStatusBadge.textContent = statusMap[state.status] || "Ready";
  }

  function renderGameOver() {
    if (state.status === "playing" || state.gameOverDismissed || isViewingHistory()) {
      el.gameOverOverlay.classList.add("hidden");
      return;
    }
    el.gameOverOverlay.classList.remove("hidden");
    let kicker = "Game Complete";
    let title = "Draw";
    let sub = "The position is drawn.";
    if (state.status === "checkmate") {
      const winner = state.stm === "w" ? "Black" : "White";
      kicker = "Decisive Finish";
      title = `${winner} Wins`;
      sub = `Checkmate in ${Math.ceil(state.moves.length / 2)} moves.`;
    } else if (state.status === "stalemate") {
      title = "Stalemate";
      sub = "No legal moves remain and the king is safe.";
    } else if (state.status === "draw_50") {
      title = "50-Move Draw";
      sub = "No capture or pawn move in 50 full moves.";
    } else if (state.status === "draw_rep") {
      title = "Threefold Repetition";
      sub = "The same position occurred three times.";
    } else if (state.status === "draw_material") {
      title = "Insufficient Material";
      sub = "Neither side has mating material.";
    }
    el.gameOverKicker.textContent = kicker;
    el.gameOverTitle.textContent = title;
    el.gameOverSub.textContent = sub;
  }

  // --- Promotion overlay ---
  function openPromotionPicker(from, to) {
    state.pendingPromo = { from, to };
    const color = state.stm;
    const pieces = ["q", "r", "b", "n"];
    el.promoChoices.innerHTML = "";
    pieces.forEach((p) => {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "promo-btn";
      btn.title = ({ q: "Queen", r: "Rook", b: "Bishop", n: "Knight" })[p];
      btn.innerHTML = PIECE_SVGS[color + p.toUpperCase()];
      btn.addEventListener("click", () => {
        el.promoOverlay.classList.add("hidden");
        const pending = state.pendingPromo;
        state.pendingPromo = null;
        if (pending) executePlayerMove(pending.from + pending.to + p);
      });
      el.promoChoices.appendChild(btn);
    });
    el.promoOverlay.classList.remove("hidden");
  }

  function closePromotionPicker() {
    state.pendingPromo = null;
    el.promoOverlay.classList.add("hidden");
  }

  // --- Pointer drag-and-drop + click-to-move ---
  let drag = null;

  function squareFromPoint(x, y) {
    const target = document.elementFromPoint(x, y);
    const sqEl = target ? target.closest(".sq") : null;
    return sqEl ? sqEl.dataset.sq : null;
  }

  function clearDragVisuals() {
    if (!drag) return;
    if (drag.ghost && drag.ghost.parentNode) drag.ghost.parentNode.removeChild(drag.ghost);
    if (drag.originPieceEl) drag.originPieceEl.classList.remove("dragging-origin");
    document.querySelectorAll(".sq.drag-over").forEach((s) => s.classList.remove("drag-over"));
    drag = null;
  }

  function attemptMoveSelection(from, to) {
    if (!from || !to || from === to) return false;
    const legal = state.legalMoves.some((m) => m.slice(0, 2) === from && m.slice(2, 4) === to);
    if (!legal) return false;
    if (isPromotionMove(from, to)) {
      state.selectedSq = null;
      renderBoard();
      openPromotionPicker(from, to);
    } else {
      executePlayerMove(from + to);
    }
    return true;
  }

  el.board.addEventListener("pointerdown", (e) => {
    if (e.button !== 0 && e.pointerType === "mouse") return;
    sound.unlock();
    if (isViewingHistory()) {
      showToast("Viewing past move — click >| or press End to resume");
      return;
    }
    if (!isHumanTurn()) return;

    const sqEl = e.target.closest(".sq");
    if (!sqEl) return;
    const sq = sqEl.dataset.sq;
    const [r, c] = sqToRC(sq);
    const piece = state.board[r][c];

    // If a piece is already selected and user clicks a legal destination, move immediately
    if (state.selectedSq && state.selectedSq !== sq) {
      if (attemptMoveSelection(state.selectedSq, sq)) {
        e.preventDefault();
        return;
      }
    }

    if (isPieceMovable(piece)) {
      e.preventDefault();
      state.selectedSq = sq;
      renderBoard();

      const freshSqEl = sqEls.get(sq);
      const originPieceEl = freshSqEl ? freshSqEl.querySelector(".piece") : null;
      const rect = freshSqEl ? freshSqEl.getBoundingClientRect() : { width: 64 };
      drag = {
        from: sq,
        piece,
        startX: e.clientX,
        startY: e.clientY,
        active: false,
        ghost: null,
        originPieceEl,
        size: rect.width * 0.94,
        pointerId: e.pointerId,
      };
      try { el.board.setPointerCapture(e.pointerId); } catch (_) {}
    } else {
      state.selectedSq = null;
      renderBoard();
    }
  });

  el.board.addEventListener("pointermove", (e) => {
    if (!drag || e.pointerId !== drag.pointerId) return;
    const dist = Math.hypot(e.clientX - drag.startX, e.clientY - drag.startY);
    if (!drag.active && dist >= 6) {
      drag.active = true;
      if (drag.originPieceEl) drag.originPieceEl.classList.add("dragging-origin");
      const ghost = document.createElement("div");
      ghost.className = "drag-ghost";
      ghost.style.width = `${drag.size}px`;
      ghost.style.height = `${drag.size}px`;
      ghost.innerHTML = PIECE_SVGS[drag.piece];
      document.body.appendChild(ghost);
      drag.ghost = ghost;
    }
    if (drag.active && drag.ghost) {
      drag.ghost.style.left = `${e.clientX}px`;
      drag.ghost.style.top = `${e.clientY}px`;
      document.querySelectorAll(".sq.drag-over").forEach((s) => s.classList.remove("drag-over"));
      const hoverSq = squareFromPoint(e.clientX, e.clientY);
      if (hoverSq && sqEls.has(hoverSq)) sqEls.get(hoverSq).classList.add("drag-over");
    }
  });

  const endDrag = (e) => {
    if (!drag || (e.pointerId !== undefined && e.pointerId !== drag.pointerId)) return;
    const { from, active } = drag;
    const dropSq = active ? squareFromPoint(e.clientX, e.clientY) : null;
    clearDragVisuals();
    if (active && dropSq && dropSq !== from) {
      const moved = attemptMoveSelection(from, dropSq);
      if (moved) state.selectedSq = null;
      renderBoard();
    }
  };
  el.board.addEventListener("pointerup", endDrag);
  el.board.addEventListener("pointercancel", () => clearDragVisuals());

  // --- Gameplay actions ---
  function playSoundForApplied(applied, inCheck, status) {
    if (status === "checkmate" || status !== "playing") {
      sound.play("gameover");
    } else if (inCheck) {
      sound.play("check");
    } else if (applied.isCastle) {
      sound.play("castle");
    } else if (applied.captured) {
      sound.play("capture");
    } else {
      sound.play("move");
    }
  }

  async function syncPosition(epoch, evaluator = null, updateEval = true, quickDepth = 0) {
    const payload = { moves: state.moves, evaluator };
    if (quickDepth > 0) payload.quick_depth = quickDepth;
    const res = await apiPost("/api/position", payload);
    if (epoch !== state.gameEpoch) return null;
    state.legalMoves = res.legal_moves || [];
    state.status = res.status || "playing";
    state.stm = res.stm || (state.moves.length % 2 === 0 ? "w" : "b");
    state.inCheck = Boolean(res.in_check);
    if (updateEval) {
      if (res.mate !== null && res.mate !== undefined) {
        state.mate = res.mate;
        state.evalCp = null;
      } else if (res.eval_cp !== null && res.eval_cp !== undefined) {
        state.evalCp = res.eval_cp;
        state.mate = null;
      }
    }
    if (res.eval_evaluator) state.activeEvaluator = res.eval_evaluator;
    return res;
  }

  async function executePlayerMove(uci) {
    const epoch = state.gameEpoch;
    const prevBoard = state.board;
    const prevMoves = state.moves.slice();
    const prevLegal = state.legalMoves.slice();

    const applied = applyUciToBoard(prevBoard, uci);
    state.selectedSq = null;
    state.hintMove = null;
    state.viewPly = null;
    state.board = applied.board;
    state.moves.push(uci);
    state.lastMove = { from: uci.slice(0, 2), to: uci.slice(2, 4) };
    state.stm = state.stm === "w" ? "b" : "w";

    // Play crisp move/capture/castle sound immediately on user input
    const optimisticCheck = isKingInCheckOnBoard(applied.board, state.stm);
    playSoundForApplied(applied, optimisticCheck, "playing");

    // Temporary SAN (refined after server confirms checkmate/check)
    const sanIdx = state.sanMoves.length;
    state.sanMoves.push(uciToSan(prevBoard, uci, prevLegal));
    render();

    try {
      // Fast depth-6 eval (~10-40ms) updates the eval bar immediately on blunders
      // (like Chess.com) without flashing 0-depth material spikes on normal trades.
      const willSearch = state.mode !== "watch";
      const pos = await syncPosition(epoch, null, true, willSearch ? 6 : 0);
      if (!pos) return;
      state.sanMoves[sanIdx] = uciToSan(prevBoard, uci, prevLegal, {
        isCheck: pos.in_check,
        isCheckmate: pos.status === "checkmate",
      });
      if (pos.status !== "playing") {
        sound.play("gameover");
      }
      render();

      if (state.status === "playing" && willSearch) {
        await requestEngineMove(epoch);
      } else if (state.status === "checkmate") {
        // Snap eval bar cleanly to the winner on checkmate
        state.mate = state.stm === "w" ? -1 : 1;
        state.evalCp = null;
        renderEvalBar();
      } else if (state.status !== "playing") {
        state.evalCp = 0;
        state.mate = null;
        renderEvalBar();
      }
    } catch (err) {
      if (epoch !== state.gameEpoch) return;
      // Roll back optimistic move
      state.board = prevBoard;
      state.moves = prevMoves;
      state.sanMoves.pop();
      state.legalMoves = prevLegal;
      state.stm = state.moves.length % 2 === 0 ? "w" : "b";
      state.lastMove = prevMoves.length
        ? { from: prevMoves[prevMoves.length - 1].slice(0, 2), to: prevMoves[prevMoves.length - 1].slice(2, 4) }
        : null;
      showBanner(`Move could not be validated: ${err.message}`);
      render();
    }
  }

  async function requestEngineMove(epoch) {
    if (epoch !== state.gameEpoch || state.status !== "playing") return;
    state.thinking = true;
    state.hintMove = null;
    renderControls();
    renderPlayerBars();

    try {
      const res = await apiPost("/api/move", {
        moves: state.moves,
        movetime: state.movetime,
        depth: 0,
        evaluator: state.evaluator,
      });
      if (epoch !== state.gameEpoch) return;

      if (res.fallback_used && res.fallback_reason) {
        showBanner(res.fallback_reason, "info");
      }

      if (res.evaluator) state.activeEvaluator = res.evaluator;
      state.telemetry = {
        depth: res.depth || 0,
        nodes: res.nodes || 0,
        nps: res.nps || 0,
        time_ms: res.time_ms || 0,
        pv: res.pv || [],
      };
      if (res.score_cp !== null && res.score_cp !== undefined) {
        state.evalCp = res.score_cp;
        state.mate = null;
      } else if (res.mate !== null && res.mate !== undefined) {
        state.mate = res.mate;
      }

      if (res.bestmove) {
        const prevBoard = state.board;
        const prevLegal = state.legalMoves.slice();
        const applied = applyUciToBoard(prevBoard, res.bestmove);
        const from = res.bestmove.slice(0, 2);
        const to = res.bestmove.slice(2, 4);

        state.board = applied.board;
        state.moves.push(res.bestmove);
        state.lastMove = { from, to };
        state.legalMoves = res.legal_after || [];
        state.status = res.status_after || "playing";
        state.stm = res.stm_after || (state.stm === "w" ? "b" : "w");
        state.inCheck = Boolean(res.in_check_after);
        state.sanMoves.push(
          uciToSan(prevBoard, res.bestmove, prevLegal, {
            isCheck: state.inCheck,
            isCheckmate: state.status === "checkmate",
          })
        );
        state.thinking = false;
        const wasLive = !isViewingHistory();
        render();
        if (wasLive) {
          animateMove(from, to, applied.piece);
          playSoundForApplied(applied, state.inCheck, state.status);
        }
      } else {
        state.legalMoves = res.legal_after || [];
        state.status = res.status_after || state.status;
        state.thinking = false;
        render();
      }

      if (state.mode === "watch" && state.status === "playing" && !state.paused && epoch === state.gameEpoch) {
        clearTimeout(state.watchTimer);
        state.watchTimer = setTimeout(() => requestEngineMove(epoch), 260);
      }
    } catch (err) {
      if (epoch !== state.gameEpoch) return;
      state.thinking = false;
      showBanner(`Engine error: ${err.message}`);
      render();
    }
  }

  async function startNewGame(opts = {}) {
    clearTimeout(state.watchTimer);
    closePromotionPicker();
    hideBanner();
    state.gameEpoch++;
    const epoch = state.gameEpoch;

    state.paused = false;
    state.thinking = false;
    state.gameOverDismissed = false;
    state.selectedSq = null;
    state.hintMove = null;
    state.lastMove = null;
    state.board = fenToBoard(STARTPOS_FEN);
    state.moves = [];
    state.sanMoves = [];
    state.viewPly = null;
    state.stm = "w";
    state.legalMoves = [];
    state.status = "playing";
    state.inCheck = false;
    state.evalCp = 0;
    state.mate = null;
    state.telemetry = { depth: 0, nodes: 0, nps: 0, time_ms: 0, pv: [] };

    if (opts.autoFlip !== false) {
      state.flipped = state.mode === "black";
      buildBoardSquares();
    }
    render();

    if (!state.engineReady) {
      await pollStatus();
      if (!state.engineReady) return;
    }

    try {
      const res = await apiPost("/api/newgame", { evaluator: state.evaluator });
      if (epoch !== state.gameEpoch) return;
      state.legalMoves = res.legal_moves || [];
      state.status = res.status || "playing";
      state.stm = res.stm || "w";
      state.inCheck = Boolean(res.in_check);
      state.evalCp = res.eval_cp ?? 0;
      state.activeEvaluator = res.evaluator || state.activeEvaluator;
      if (res.fallback_used && res.fallback_reason) {
        showBanner(res.fallback_reason, "info");
      }
      render();

      if (state.mode === "black" || state.mode === "watch") {
        await requestEngineMove(epoch);
      }
    } catch (err) {
      if (epoch !== state.gameEpoch) return;
      showBanner(`Unable to start game: ${err.message}`);
    }
  }

  async function undoMove() {
    if (state.moves.length === 0) return;
    clearTimeout(state.watchTimer);
    closePromotionPicker();
    state.gameEpoch++;
    const epoch = state.gameEpoch;
    state.thinking = false;
    state.gameOverDismissed = false;
    state.hintMove = null;
    state.selectedSq = null;

    let count = 1;
    if (state.mode === "white" && state.stm === "w" && state.moves.length >= 2) count = 2;
    if (state.mode === "black" && state.stm === "b" && state.moves.length >= 2) count = 2;

    state.moves = state.moves.slice(0, -count);
    state.sanMoves = state.sanMoves.slice(0, -count);
    state.viewPly = null;
    state.board = replayMovesFromStart(state.moves);
    state.lastMove = state.moves.length
      ? { from: state.moves[state.moves.length - 1].slice(0, 2), to: state.moves[state.moves.length - 1].slice(2, 4) }
      : null;
    state.mate = null;
    state.telemetry.pv = [];
    render();

    try {
      await syncPosition(epoch);
      render();
    } catch (err) {
      if (epoch !== state.gameEpoch) return;
      showBanner(`Undo sync failed: ${err.message}`);
    }
  }

  async function requestHint() {
    if (!isHumanTurn() || !state.engineReady) return;
    const epoch = state.gameEpoch;
    state.btnHintBusy = true;
    el.btnHint.disabled = true;
    el.btnHint.textContent = "Thinking...";
    if (el.btnSideHint) el.btnSideHint.disabled = true;
    try {
      const res = await apiPost("/api/move", {
        moves: state.moves,
        movetime: Math.min(state.movetime, 1000),
        depth: 0,
        evaluator: state.evaluator,
      });
      if (epoch !== state.gameEpoch) return;
      if (res.bestmove) {
        state.hintMove = { from: res.bestmove.slice(0, 2), to: res.bestmove.slice(2, 4) };
        if (res.score_cp !== null && res.score_cp !== undefined) {
          state.evalCp = res.score_cp;
          state.mate = null;
        }
        state.telemetry = {
          depth: res.depth || 0,
          nodes: res.nodes || 0,
          nps: res.nps || 0,
          time_ms: res.time_ms || 0,
          pv: res.pv || [],
        };
        render();
      }
    } catch (err) {
      showBanner(`Hint error: ${err.message}`);
    } finally {
      el.btnHint.textContent = "Hint";
      renderControls();
    }
  }

  function exportPgn() {
    if (state.sanMoves.length === 0) {
      showToast("No moves to copy yet.");
      return;
    }
    const today = new Date().toISOString().slice(0, 10).replace(/-/g, ".");
    const whiteName = state.mode === "white" ? "Human" : `FORGED ${state.activeEvaluator}`;
    const blackName = state.mode === "black" ? "Human" : `FORGED ${state.activeEvaluator}`;
    let result = "*";
    if (state.status === "checkmate") result = state.stm === "w" ? "0-1" : "1-0";
    else if (state.status !== "playing") result = "1/2-1/2";

    const lines = [
      `[Event "FORGED Chess AI Local Match"]`,
      `[Date "${today}"]`,
      `[White "${whiteName}"]`,
      `[Black "${blackName}"]`,
      `[Result "${result}"]`,
      "",
    ];
    const movetext = [];
    for (let i = 0; i < state.sanMoves.length; i += 2) {
      let pair = `${i / 2 + 1}. ${state.sanMoves[i]}`;
      if (state.sanMoves[i + 1]) pair += ` ${state.sanMoves[i + 1]}`;
      movetext.push(pair);
    }
    lines.push(movetext.join(" ") + " " + result);
    const pgn = lines.join("\n");

    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(pgn).then(
        () => showToast("PGN copied to clipboard"),
        () => showToast("Clipboard blocked — copy manually")
      );
    } else {
      showToast("Clipboard unavailable");
    }
  }

  // --- Status Polling ---
  function renderServerStatus(st) {
    state.lastServerStatus = st;
    state.engineReady = Boolean(st.engine_ready);
    state.nnueAvailable = Boolean(st.nnue_available);

    // Default to Trained NNUE once available on initial load
    if (!state.evaluatorInitialized) {
      state.evaluator = state.nnueAvailable ? "nnue" : "pesto";
      state.evaluatorInitialized = true;
    } else if (!state.nnueAvailable && state.evaluator === "nnue") {
      state.evaluator = "pesto";
    }

    if (st.active_evaluator) state.activeEvaluator = st.active_evaluator;

    el.statusPill.classList.remove("status-loading", "status-nnue", "status-pesto", "status-offline");
    if (!st.engine_ready) {
      el.statusPill.classList.add("status-offline");
      el.statusText.textContent = "Engine Offline";
    } else if (state.nnueAvailable && state.evaluator === "nnue") {
      el.statusPill.classList.add("status-nnue");
      el.statusText.textContent = "NNUE Ready";
    } else {
      el.statusPill.classList.add("status-pesto");
      el.statusText.textContent = state.nnueAvailable ? "PeSTO Active" : "PeSTO Baseline";
    }

    if (state.nnueAvailable) {
      el.nnueNote.textContent = `NNUE loaded (${formatBytes(st.nnue_size_bytes)})`;
      el.nnueNote.className = "mini-note ready";
    } else {
      el.nnueNote.textContent = "NNUE not trained yet";
      el.nnueNote.className = "mini-note warn";
    }

    const metaLines = [];
    if (st.model_stats) {
      const m = st.model_stats;
      const vl = m.best_val_loss !== null && m.best_val_loss !== undefined ? Number(m.best_val_loss).toFixed(4) : "—";
      metaLines.push(`Model: ${m.epochs_logged} epochs logged · Best val loss ${vl}`);
    }
    if (st.data_stats) {
      const d = st.data_stats;
      const pos = d.train_positions || d.positions_train || d.total_positions;
      const games = d.parsed_games || d.games_parsed || d.total_games || d.games;
      if (pos || games) {
        metaLines.push(`Dataset: ${games ? Number(games).toLocaleString() + " games" : ""}${games && pos ? " · " : ""}${pos ? Number(pos).toLocaleString() + " positions" : ""}`);
      }
    }
    metaLines.push("100% local in your browser · Zero cloud telemetry.");
    el.modelMeta.innerHTML = metaLines.map((l) => `<span>${l}</span>`).join("");

    renderControls();
    renderTelemetry();
  }

  async function pollStatus() {
    try {
      const wasReady = state.engineReady;
      const st = await apiGet("/api/status");
      renderServerStatus(st);
      if (!wasReady && st.engine_ready && state.moves.length === 0 && state.legalMoves.length === 0) {
        await startNewGame({ autoFlip: false });
      }
      // Poll faster until both engine and NNUE are ready
      const nextMs = st.engine_ready && st.nnue_available ? 20_000 : 4_000;
      clearTimeout(state.statusTimer);
      state.statusTimer = setTimeout(pollStatus, nextMs);
    } catch (err) {
      el.statusPill.classList.remove("status-loading", "status-nnue", "status-pesto");
      el.statusPill.classList.add("status-offline");
      el.statusText.textContent = "Server Offline";
      clearTimeout(state.statusTimer);
      state.statusTimer = setTimeout(pollStatus, 5_000);
    }
  }

  // --- Wire UI Events ---
  el.bannerClose.addEventListener("click", hideBanner);

  const toggleSound = () => {
    sound.enabled = !sound.enabled;
    localStorage.setItem("forged_chess_sound", sound.enabled ? "1" : "0");
    if (sound.enabled) {
      sound.unlock();
      sound.play("move");
    }
    updateSoundUI();
  };
  el.btnSound.addEventListener("click", toggleSound);
  if (el.btnSideSound) el.btnSideSound.addEventListener("click", toggleSound);
  if (el.btnMaximizeTop) el.btnMaximizeTop.addEventListener("click", () => toggleMaximize());
  if (el.btnSideMaximize) el.btnSideMaximize.addEventListener("click", () => toggleMaximize());

  el.modeButtons.forEach((btn) => {
    btn.addEventListener("click", () => {
      const mode = btn.dataset.mode;
      if (mode === state.mode) return;
      state.mode = mode;
      startNewGame({ autoFlip: true });
    });
  });

  el.evalButtons.forEach((btn) => {
    btn.addEventListener("click", async () => {
      const ev = btn.dataset.eval;
      if (ev === "nnue" && !state.nnueAvailable) {
        showToast("models/nnue.bin is not ready yet.");
        return;
      }
      state.evaluator = ev;
      renderControls();
      if (state.lastServerStatus) renderServerStatus({ ...state.lastServerStatus, active_evaluator: ev === "nnue" ? "NNUE" : "PeSTO" });
      if (state.engineReady && !state.thinking) {
        try {
          await syncPosition(state.gameEpoch, ev);
          render();
          showToast(`Switched evaluator to ${ev === "nnue" ? "Trained NNUE" : "PeSTO Baseline"}`);
        } catch (err) {
          showBanner(`Could not switch evaluator: ${err.message}`);
        }
      }
    });
  });

  el.timeButtons.forEach((btn) => {
    btn.addEventListener("click", () => {
      state.movetime = Number(btn.dataset.time) || 600;
      renderControls();
    });
  });

  const flipBoard = () => {
    state.flipped = !state.flipped;
    buildBoardSquares();
    render();
  };
  const togglePause = () => {
    state.paused = !state.paused;
    renderControls();
    renderPlayerBars();
    if (!state.paused && state.mode === "watch" && !state.thinking && state.status === "playing") {
      requestEngineMove(state.gameEpoch);
    }
  };
  el.btnNewGame.addEventListener("click", () => startNewGame({ autoFlip: true }));
  el.btnPlayAgain.addEventListener("click", () => startNewGame({ autoFlip: true }));
  el.btnReviewBoard.addEventListener("click", () => {
    state.gameOverDismissed = true;
    renderGameOver();
  });
  el.btnUndo.addEventListener("click", () => undoMove());
  el.btnFlip.addEventListener("click", flipBoard);
  el.btnPause.addEventListener("click", togglePause);
  el.btnHint.addEventListener("click", () => requestHint());
  if (el.btnSideUndo) el.btnSideUndo.addEventListener("click", () => undoMove());
  if (el.btnSideHint) el.btnSideHint.addEventListener("click", () => requestHint());
  if (el.btnSideFlip) el.btnSideFlip.addEventListener("click", flipBoard);
  if (el.btnSidePause) el.btnSidePause.addEventListener("click", togglePause);
  if (el.btnSideNew) el.btnSideNew.addEventListener("click", () => startNewGame({ autoFlip: true }));
  if (el.btnMvFirst) el.btnMvFirst.addEventListener("click", () => goToPly(0));
  if (el.btnMvPrev) el.btnMvPrev.addEventListener("click", () => stepHistory(-1));
  if (el.btnMvNext) el.btnMvNext.addEventListener("click", () => stepHistory(1));
  if (el.btnMvLast) el.btnMvLast.addEventListener("click", () => goToPly(state.moves.length));
  if (el.movesPlyBadge) el.movesPlyBadge.addEventListener("click", () => goToPly(state.moves.length));
  if (el.movesTbody) {
    el.movesTbody.addEventListener("click", (e) => {
      const cell = e.target.closest("td.mv-cell.clickable");
      if (!cell || !cell.dataset.ply) return;
      goToPly(Number(cell.dataset.ply));
    });
    el.movesTbody.addEventListener("keydown", (e) => {
      if (e.key !== "Enter" && e.key !== " ") return;
      const cell = e.target.closest("td.mv-cell.clickable");
      if (!cell || !cell.dataset.ply) return;
      e.preventDefault();
      goToPly(Number(cell.dataset.ply));
    });
  }
  el.btnCopyPgn.addEventListener("click", () => exportPgn());

  // Keyboard shortcuts: Esc, F (maximize), Ctrl+Z (undo), H (hint), X (flip), Arrows/Home/End (move history)
  window.addEventListener("keydown", (e) => {
    const tag = e.target && e.target.tagName ? e.target.tagName.toLowerCase() : "";
    if (tag === "input" || tag === "textarea" || tag === "select") return;
    if (e.key === "Escape") {
      if (state.pendingPromo) closePromotionPicker();
      else if (state.selectedSq) {
        state.selectedSq = null;
        renderBoard();
      } else if (state.maximized) {
        toggleMaximize(false);
      }
    } else if (!e.ctrlKey && !e.metaKey && !e.altKey) {
      if (e.key === "ArrowLeft" && state.moves.length > 0) {
        e.preventDefault();
        stepHistory(-1);
        return;
      }
      if (e.key === "ArrowRight" && state.moves.length > 0) {
        e.preventDefault();
        stepHistory(1);
        return;
      }
      if (e.key === "Home" && state.moves.length > 0) {
        e.preventDefault();
        goToPly(0);
        return;
      }
      if (e.key === "End" && state.moves.length > 0) {
        e.preventDefault();
        goToPly(state.moves.length);
        return;
      }
      const k = e.key.toLowerCase();
      if (k === "f") toggleMaximize();
      else if (k === "h" && isHumanTurn()) requestHint();
      else if (k === "x") flipBoard();
    } else if ((e.ctrlKey || e.metaKey) && !e.shiftKey && e.key.toLowerCase() === "z") {
      if (state.moves.length > 0 && state.engineReady) {
        e.preventDefault();
        undoMove();
      }
    }
  });

  // --- Boot ---
  updateSoundUI();
  applyMaximizeUI();
  buildBoardSquares();
  render();
  pollStatus();
})();
