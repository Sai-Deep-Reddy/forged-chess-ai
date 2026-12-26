"""
Live Watchable Match Arena — FORGED NNUE vs Stockfish 19 (Calibrated Elo).
Runs independently on http://127.0.0.1:8095 (does NOT touch web/server.py on 8090).

Features:
- Watch live move-by-move in your browser with animated eval bar, depth, NPS, and move list.
- Pick FORGED NNUE think time (Fast 0.4s / Balanced 1.0s / Strong 1.5s / Deep 3.0s).
- Pick opponent Elo (1800 / 2200 / 2500 / 2882).
- Swap colors (NNUE as White or Black), Pause/Resume, Stop, Start Fresh Match.
"""

from __future__ import annotations

import argparse
import json
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Dict, List, Optional

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
from run_vs_2882 import (  # noqa: E402
    ENGINE_PATH,
    NNUE_PATH,
    START_BOARD,
    UCIEngine,
    apply_uci,
    board_to_fen_pieces,
    find_stockfish,
    uci_to_san,
)

HTML_PAGE = r"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width,initial-scale=1" />
<title>FORGED Live Arena — NNUE vs Stockfish (2882 Elo)</title>
<style>
  :root {
    --bg:#121416; --panel:#1A1C1E; --panel2:#222528; --border:#363023;
    --text:#E2E2E5; --muted:#C6BCB0; --dim:#8E8578; --brass:#E6C275; --teal:#A0CFCD; --ember:#B84A24;
    --light:#D7CDB8; --dark:#636B6E;
  }
  * { box-sizing:border-box; }
  body { margin:0; background:var(--bg); color:var(--text); font-family:Lato,-apple-system,Segoe UI,Roboto,sans-serif; min-height:100vh; display:flex; flex-direction:column; padding:12px 16px; }
  header { width:100%; max-width:1100px; margin:0 auto 10px; display:flex; justify-content:space-between; align-items:center; gap:10px; padding-bottom:8px; border-bottom:1px solid var(--border); flex-wrap:wrap; }
  h1 { margin:0; font-family:Georgia,serif; font-size:23px; font-weight:600; }
  .pill { font-family:Consolas,monospace; font-size:11.5px; padding:4px 10px; border-radius:999px; border:1px solid var(--border); background:var(--panel); color:var(--teal); display:inline-flex; align-items:center; gap:7px; }
  .dot { width:8px; height:8px; border-radius:50%; background:var(--dim); }
  .pill.live .dot { background:#6B9E78; box-shadow:0 0 8px rgba(107,158,120,.8); animation:pulse 1.1s infinite; }
  @keyframes pulse { 0%,100%{opacity:.45} 50%{opacity:1} }
  .wrap { width:100%; max-width:1100px; margin:0 auto; display:grid; grid-template-columns:28px minmax(260px,min(calc(100vh - 140px),580px)) minmax(280px,1fr); gap:12px; align-items:start; }
  .eval-wrap { height:min(calc(100vh - 140px),580px); background:#202327; border:1px solid var(--border); border-radius:6px; position:relative; overflow:hidden; display:flex; flex-direction:column; justify-content:flex-end; }
  .eval-fill { width:100%; background:#E8E0CF; height:50%; transition:height 260ms ease; }
  .eval-mid { position:absolute; top:50%; left:0; right:0; height:1px; background:rgba(184,74,36,.5); }
  .eval-txt { position:absolute; bottom:4px; left:0; right:0; text-align:center; font-family:Consolas,monospace; font-size:9px; font-weight:700; color:#1A1C1E; }
  .board-col { display:flex; flex-direction:column; gap:6px; }
  .pbar { display:flex; justify-content:space-between; align-items:center; background:var(--panel); border:1px solid var(--border); border-radius:7px; padding:5px 10px; font-size:13px; font-weight:600; min-height:34px; }
  .pbar .tag { font-family:Consolas,monospace; font-size:11px; color:var(--brass); }
  .pbar.active { border-color:rgba(160,207,205,.65); box-shadow:0 0 0 1px rgba(160,207,205,.25); }
  .board { width:100%; aspect-ratio:1/1; display:grid; grid-template-columns:repeat(8,1fr); grid-template-rows:repeat(8,1fr); border:1px solid var(--border); border-radius:8px; overflow:hidden; box-shadow:0 16px 42px rgba(0,0,0,.45); }
  .sq { position:relative; display:flex; align-items:center; justify-content:center; }
  .sq.l { background:var(--light); } .sq.d { background:var(--dark); }
  .sq.hl::after { content:""; position:absolute; inset:0; background:rgba(160,207,205,.42); pointer-events:none; }
  .sq svg { width:86%; height:86%; position:relative; z-index:2; filter:drop-shadow(0 2px 2px rgba(0,0,0,.3)); }
  .side { background:var(--panel); border:1px solid var(--border); border-radius:10px; padding:12px; display:flex; flex-direction:column; gap:10px; max-height:calc(100vh - 86px); }
  .cfg { display:grid; grid-template-columns:1fr 1fr; gap:8px; }
  label.fld { display:flex; flex-direction:column; gap:3px; font-size:10px; color:var(--dim); text-transform:uppercase; letter-spacing:.5px; font-weight:700; }
  select { background:var(--bg); color:var(--text); border:1px solid var(--border); border-radius:6px; padding:6px 8px; font-size:12px; font-family:inherit; }
  .btns { display:flex; gap:6px; flex-wrap:wrap; }
  button { background:var(--panel2); color:var(--text); border:1px solid var(--border); border-radius:999px; padding:7px 14px; font-size:12px; font-weight:700; cursor:pointer; }
  button:hover { border-color:var(--brass); color:var(--brass); }
  button.primary { background:var(--brass); color:#241900; border-color:var(--brass); }
  .stats { display:grid; grid-template-columns:repeat(3,1fr); gap:6px; font-family:Consolas,monospace; }
  .stat { background:var(--bg); border:1px solid rgba(255,255,255,.06); border-radius:6px; padding:6px 8px; }
  .stat small { display:block; font-size:9px; color:var(--dim); text-transform:uppercase; }
  .stat b { font-size:13px; color:var(--brass); }
  .moves { flex:1; overflow-y:auto; background:var(--bg); border:1px solid rgba(255,255,255,.06); border-radius:6px; padding:6px; min-height:140px; max-height:320px; font-family:Consolas,monospace; font-size:12.5px; }
  .mrow { display:grid; grid-template-columns:34px 1fr 1fr; padding:2px 4px; }
  .mnum { color:var(--dim); }
  .mcell { padding:2px 6px; border-radius:4px; color:var(--muted); }
  .mcell.active { background:rgba(230,194,117,.2); color:var(--brass); font-weight:700; }
  .result-banner { padding:8px 12px; border-radius:8px; background:rgba(230,194,117,.14); border:1px solid rgba(230,194,117,.45); color:var(--brass); font-weight:700; font-size:13px; text-align:center; display:none; }
  @media (max-width:860px) { .wrap { grid-template-columns:22px 1fr; } .eval-wrap { height:400px; } .side { grid-column:1/-1; max-height:none; } }
</style>
</head>
<body>
<header>
  <h1>FORGED Live Arena &mdash; NNUE vs Stockfish 19</h1>
  <span class="pill" id="pill"><span class="dot"></span><span id="statusTxt">Idle</span></span>
</header>
<div class="wrap">
  <div class="eval-wrap"><div class="eval-fill" id="ef"></div><div class="eval-mid"></div><div class="eval-txt" id="et">0.0</div></div>
  <div class="board-col">
    <div class="pbar" id="topBar"><span id="topName">FORGED NNUE (Black)</span><span class="tag" id="topTag">Deep 3.0s</span></div>
    <div class="board" id="board"></div>
    <div class="pbar" id="botBar"><span id="botName">Stockfish 19 (White)</span><span class="tag" id="botTag">2882 Elo</span></div>
  </div>
  <div class="side">
    <div class="cfg">
      <label class="fld">NNUE Side
        <select id="nnueSide">
          <option value="b" selected>Black</option>
          <option value="w">White</option>
        </select>
      </label>
      <label class="fld">Opponent Elo
        <select id="elo">
          <option value="1800">1800 (Club+)</option>
          <option value="2200">2200 (Master)</option>
          <option value="2500">2500 (GM)</option>
          <option value="2882" selected>2882 (Magnus Peak)</option>
        </select>
      </label>
      <label class="fld">NNUE Think Time
        <select id="nnueMs">
          <option value="400">Fast (0.4s)</option>
          <option value="1000">Balanced (1.0s)</option>
          <option value="1500">Strong (1.5s)</option>
          <option value="3000" selected>Deep (3.0s)</option>
        </select>
      </label>
      <label class="fld">Stockfish Think Time
        <select id="sfMs">
          <option value="250">0.25s</option>
          <option value="400" selected>0.4s</option>
          <option value="800">0.8s</option>
          <option value="1500">1.5s</option>
        </select>
      </label>
    </div>
    <div class="btns">
      <button class="primary" id="btnStart">Start Live Match</button>
      <button id="btnPause">Pause</button>
      <button id="btnStop">Stop</button>
    </div>
    <div class="result-banner" id="resBanner"></div>
    <div class="stats">
      <div class="stat"><small>Move</small><b id="sMove">0</b></div>
      <div class="stat"><small>Eval (W)</small><b id="sEval">0.0</b></div>
      <div class="stat"><small>Last Depth</small><b id="sDepth">—</b></div>
      <div class="stat"><small>Last NPS</small><b id="sNps">—</b></div>
      <div class="stat"><small>Think</small><b id="sTime">—</b></div>
      <div class="stat"><small>Turn</small><b id="sTurn">—</b></div>
    </div>
    <div class="moves" id="moves"></div>
  </div>
</div>
<script>
const W="#F5EFE2", WS="#1C1F23", B="#202327", BH="#CFC6B6";
const SVG = {
  wk:`<svg viewBox="0 0 45 45"><g fill="none" stroke="${WS}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M22.5 11.6V6M20 8h5"/><path d="M22.5 25s4.5-7.5 3-10.5c0 0-1-2.5-3-2.5s-3 2.5-3 2.5c-1.5 3 3 10.5 3 10.5" fill="${W}"/><path d="M11.5 37c5.5 3.5 15.5 3.5 21 0v-7s9-4.5 6-10.5c-4-6.5-13.5-3.5-16 4V27v-3.5c-3.5-7.5-13-10.5-16-4-3 6 5 10 5 10V37z" fill="${W}"/></g></svg>`,
  wq:`<svg viewBox="0 0 45 45"><g fill="${W}" stroke="${WS}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><circle cx="6" cy="12" r="2.2"/><circle cx="14" cy="9" r="2.2"/><circle cx="22.5" cy="8" r="2.2"/><circle cx="31" cy="9" r="2.2"/><circle cx="39" cy="12" r="2.2"/><path d="M9 26c8.5-1.5 21-1.5 27 0l2-12-7 11V11l-5.5 13.5-3-15-3 15-5.5-14V25L7 14l2 12z"/><path d="M9 26c0 2 1.5 2 2.5 4 1 1.5 1 1 .5 3.5-1.5 1-1.5 2.5-1.5 2.5-1.5 1.5.5 2.5.5 2.5 6.5 1 16.5 1 23 0 0 0 1.5-1 0-2.5 0 0 .5-1.5-1-2.5-.5-2.5-.5-2 .5-3.5 1-2 2.5-2 2.5-4-8.5-1.5-18.5-1.5-27 0z"/></g></svg>`,
  wr:`<svg viewBox="0 0 45 45"><g fill="${W}" stroke="${WS}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M9 39h27v-3H9v3zm3-3v-4h21v4H12zm-1-22V9h4v2h5V9h5v2h5V9h4v5"/><path d="M34 14l-3 3H14l-3-3M31 17v12.5H14V17M31 29.5l1.5 2.5h-20l1.5-2.5"/></g></svg>`,
  wb:`<svg viewBox="0 0 45 45"><g fill="none" stroke="${WS}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><g fill="${W}"><path d="M9 36c3.4-1 10.1.4 13.5-2 3.4 2.4 10.1 1 13.5 2 0 0 1.6.5 3 2-.7 1-1.6 1-3 .5-3.4-1-10.1.5-13.5-1-3.4 1.5-10.1 0-13.5 1-1.4.5-2.3.5-3-.5 1.4-1.9 3-2 3-2z"/><path d="M15 32c2.5 2.5 12.5 2.5 15 0 .5-1.5 0-2 0-2 0-2.5-2.5-4-2.5-4 5.5-1.5 6-11.5-5-15.5-11 4-10.5 14-5 15.5 0 0-2.5 1.5-2.5 4 0 0-.5.5 0 2z"/><circle cx="22.5" cy="8" r="2.5"/></g><path d="M17.5 26h10M15 30h15m-7.5-14.5v5M20 18h5"/></g></svg>`,
  wn:`<svg viewBox="0 0 45 45"><g fill="${W}" stroke="${WS}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M22 10c10.5 1 16.5 8 16 29H15c0-9 10-6.5 8-21"/><path d="M24 18c.38 2.91-5.55 7.37-8 9-3 2-2.82 4.34-5 4-1.04-.94 1.41-3.04 0-3-1 0 .19 1.23-1 2-1 0-4 1-4-4 0-2 6-12 6-12s1.89-1.9 2-3.5c-.73-.99-.5-2-.5-3 1-1 3 2.5 3 2.5h2s.78-1.99 2.5-3c1 0 1 3 1 3"/></g></svg>`,
  wp:`<svg viewBox="0 0 45 45"><path d="M22.5 9c-2.21 0-4 1.79-4 4 0 .89.29 1.71.78 2.38C17.33 16.5 16 18.59 16 21c0 2.03.94 3.84 2.41 5.03-3 1.06-7.41 5.55-7.41 13.47h23c0-7.92-4.41-12.41-7.41-13.47 1.47-1.19 2.41-3 2.41-5.03 0-2.41-1.33-4.5-3.28-5.62.49-.67.78-1.49.78-2.38 0-2.21-1.79-4-4-4z" fill="${W}" stroke="${WS}" stroke-width="1.5"/></svg>`,
  bk:`<svg viewBox="0 0 45 45"><g fill="none" stroke="${BH}" stroke-width="1.25" stroke-linecap="round" stroke-linejoin="round"><path d="M22.5 11.6V6M20 8h5" stroke-width="1.7"/><path d="M22.5 25s4.5-7.5 3-10.5c0 0-1-2.5-3-2.5s-3 2.5-3 2.5c-1.5 3 3 10.5 3 10.5" fill="${B}"/><path d="M11.5 37c5.5 3.5 15.5 3.5 21 0v-7s9-4.5 6-10.5c-4-6.5-13.5-3.5-16 4V27v-3.5c-3.5-7.5-13-10.5-16-4-3 6 5 10 5 10V37z" fill="${B}"/></g></svg>`,
  bq:`<svg viewBox="0 0 45 45"><g fill="${B}" stroke="${BH}" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"><circle cx="6" cy="12" r="2.2"/><circle cx="14" cy="9" r="2.2"/><circle cx="22.5" cy="8" r="2.2"/><circle cx="31" cy="9" r="2.2"/><circle cx="39" cy="12" r="2.2"/><path d="M9 26c8.5-1.5 21-1.5 27 0l2-12-7 11V11l-5.5 13.5-3-15-3 15-5.5-14V25L7 14l2 12z"/><path d="M9 26c0 2 1.5 2 2.5 4 1 1.5 1 1 .5 3.5-1.5 1-1.5 2.5-1.5 2.5-1.5 1.5.5 2.5.5 2.5 6.5 1 16.5 1 23 0 0 0 1.5-1 0-2.5 0 0 .5-1.5-1-2.5-.5-2.5-.5-2 .5-3.5 1-2 2.5-2 2.5-4-8.5-1.5-18.5-1.5-27 0z"/></g></svg>`,
  br:`<svg viewBox="0 0 45 45"><g fill="${B}" stroke="${BH}" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"><path d="M9 39h27v-3H9v3zm3.5-7l1.5-2.5h17l1.5 2.5h-20zm-.5 4v-4h21v4H12z"/><path d="M14 29.5v-13h17v13H14zM14 16.5L11 14h23l-3 2.5H14zM11 14V9h4v2h5V9h5v2h5V9h4v5H11z"/></g></svg>`,
  bb:`<svg viewBox="0 0 45 45"><g fill="none" stroke="${BH}" stroke-width="1.25" stroke-linecap="round" stroke-linejoin="round"><g fill="${B}"><path d="M9 36c3.4-1 10.1.4 13.5-2 3.4 2.4 10.1 1 13.5 2 0 0 1.6.5 3 2-.7 1-1.6 1-3 .5-3.4-1-10.1.5-13.5-1-3.4 1.5-10.1 0-13.5 1-1.4.5-2.3.5-3-.5 1.4-1.9 3-2 3-2z"/><path d="M15 32c2.5 2.5 12.5 2.5 15 0 .5-1.5 0-2 0-2 0-2.5-2.5-4-2.5-4 5.5-1.5 6-11.5-5-15.5-11 4-10.5 14-5 15.5 0 0-2.5 1.5-2.5 4 0 0-.5.5 0 2z"/><circle cx="22.5" cy="8" r="2.5"/></g><path d="M17.5 26h10M15 30h15m-7.5-14.5v5M20 18h5"/></g></svg>`,
  bn:`<svg viewBox="0 0 45 45"><g fill="${B}" stroke="${BH}" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"><path d="M22 10c10.5 1 16.5 8 16 29H15c0-9 10-6.5 8-21"/><path d="M24 18c.38 2.91-5.55 7.37-8 9-3 2-2.82 4.34-5 4-1.04-.94 1.41-3.04 0-3-1 0 .19 1.23-1 2-1 0-4 1-4-4 0-2 6-12 6-12s1.89-1.9 2-3.5c-.73-.99-.5-2-.5-3 1-1 3 2.5 3 2.5h2s.78-1.99 2.5-3c1 0 1 3 1 3"/></g></svg>`,
  bp:`<svg viewBox="0 0 45 45"><path d="M22.5 9c-2.21 0-4 1.79-4 4 0 .89.29 1.71.78 2.38C17.33 16.5 16 18.59 16 21c0 2.03.94 3.84 2.41 5.03-3 1.06-7.41 5.55-7.41 13.47h23c0-7.92-4.41-12.41-7.41-13.47 1.47-1.19 2.41-3 2.41-5.03 0-2.41-1.33-4.5-3.28-5.62.49-.67.78-1.49.78-2.38 0-2.21-1.79-4-4-4z" fill="${B}" stroke="${BH}" stroke-width="1.25"/></svg>`
};
const FILES="abcdefgh";
let lastPly = -1;
function parseFen(fen) {
  const g=[];
  for (const row of fen.split("/")) {
    for (const ch of row) {
      if (ch>="1" && ch<="8") for (let i=0;i<+ch;i++) g.push(null);
      else g.push((ch===ch.toUpperCase()?"w":"b")+ch.toLowerCase());
    }
  }
  return g;
}
function fmtEval(m) {
  if (!m) return "0.0";
  if (m.white_mate !== null && m.white_mate !== undefined) return (m.white_mate>0?"+M":"-M")+Math.abs(m.white_mate);
  if (m.white_cp === null || m.white_cp === undefined) return "0.0";
  const v = m.white_cp/100; return Math.abs(v)<0.05?"0.0":(v>0?"+":"")+v.toFixed(1);
}
function render(s) {
  const pill = document.getElementById("pill");
  pill.classList.toggle("live", s.running && !s.paused);
  document.getElementById("statusTxt").textContent = s.running ? (s.paused ? "Paused" : "LIVE") : (s.result !== "*" ? "Finished: "+s.result : "Idle");
  document.getElementById("topName").textContent = s.black_name;
  document.getElementById("topTag").textContent = s.black_tag;
  document.getElementById("botName").textContent = s.white_name;
  document.getElementById("botTag").textContent = s.white_tag;
  document.getElementById("topBar").classList.toggle("active", s.running && s.stm === "b");
  document.getElementById("botBar").classList.toggle("active", s.running && s.stm === "w");
  document.getElementById("btnPause").textContent = s.paused ? "Resume" : "Pause";

  const rb = document.getElementById("resBanner");
  if (!s.running && s.result !== "*") {
    rb.style.display = "block";
    rb.textContent = `Game Over — ${s.result} (${s.termination})`;
  } else {
    rb.style.display = "none";
  }

  const grid = parseFen(s.fen);
  const mv = s.moves.length ? s.moves[s.moves.length-1] : null;
  const fSq = mv ? mv.uci.slice(0,2) : "", tSq = mv ? mv.uci.slice(2,4) : "";
  if (s.moves.length !== lastPly) {
    lastPly = s.moves.length;
    const b = document.getElementById("board"); b.innerHTML="";
    for (let i=0;i<64;i++) {
      const r=Math.floor(i/8), c=i%8, sq=FILES[c]+(8-r);
      const d=document.createElement("div");
      d.className="sq "+((r+c)%2===0?"l":"d")+((sq===fSq||sq===tSq)?" hl":"");
      if (grid[i]) d.innerHTML=SVG[grid[i]];
      b.appendChild(d);
    }
    const box = document.getElementById("moves"); box.innerHTML="";
    for (let i=0;i<s.moves.length;i+=2) {
      const row=document.createElement("div"); row.className="mrow";
      const n=document.createElement("div"); n.className="mnum"; n.textContent=(i/2+1)+"."; row.appendChild(n);
      const c1=document.createElement("div"); c1.className="mcell"+(i===s.moves.length-1?" active":""); c1.textContent=s.moves[i].san; row.appendChild(c1);
      const c2=document.createElement("div"); c2.className="mcell"+(i+1===s.moves.length-1?" active":""); if(s.moves[i+1]) c2.textContent=s.moves[i+1].san; row.appendChild(c2);
      box.appendChild(row);
    }
    box.scrollTop = box.scrollHeight;
  }

  const ev = fmtEval(mv);
  const cp = mv ? (mv.white_mate!==null && mv.white_mate!==undefined ? (mv.white_mate>0?1200:-1200) : (mv.white_cp||0)) : 20;
  document.getElementById("ef").style.height = Math.max(4, Math.min(96, 100/(1+Math.exp(-cp/260))))+"%";
  document.getElementById("et").textContent = ev;
  document.getElementById("sMove").textContent = Math.ceil(s.moves.length/2);
  document.getElementById("sEval").textContent = ev;
  document.getElementById("sDepth").textContent = mv && mv.depth ? "d"+mv.depth : "—";
  document.getElementById("sNps").textContent = mv && mv.nps ? (mv.nps/1e6).toFixed(2)+"M" : "—";
  document.getElementById("sTime").textContent = mv && mv.time_ms ? mv.time_ms+"ms" : "—";
  document.getElementById("sTurn").textContent = s.running ? (s.stm==="w"?"White":"Black") : "Done";
}
async function post(url, body={}) {
  await fetch(url, {method:"POST", headers:{"Content-Type":"application/json"}, body:JSON.stringify(body)});
}
document.getElementById("btnStart").onclick = () => post("/api/start", {
  nnue_side: document.getElementById("nnueSide").value,
  elo: +document.getElementById("elo").value,
  nnue_ms: +document.getElementById("nnueMs").value,
  sf_ms: +document.getElementById("sfMs").value,
});
document.getElementById("btnPause").onclick = () => post("/api/pause");
document.getElementById("btnStop").onclick = () => post("/api/stop");
async function poll() {
  try {
    const r = await fetch("/api/state", {cache:"no-store"});
    render(await r.json());
  } catch (e) {}
  setTimeout(poll, 350);
}
poll();
</script>
</body>
</html>
"""


class ArenaState:
    def __init__(self) -> None:
        self.lock = threading.Lock()
        self.running = False
        self.paused = False
        self.stop_flag = False
        self.match_id = 0
        self.stm = "w"
        self.fen = board_to_fen_pieces(START_BOARD)
        self.moves: List[dict] = []
        self.result = "*"
        self.termination = ""
        self.white_name = "Stockfish 19 (White)"
        self.white_tag = "2882 Elo · 0.4s"
        self.black_name = "FORGED NNUE (Black)"
        self.black_tag = "771 KB NNUE · Deep 3.0s"

    def snapshot(self) -> dict:
        with self.lock:
            return {
                "running": self.running,
                "paused": self.paused,
                "stm": self.stm,
                "fen": self.fen,
                "moves": list(self.moves),
                "result": self.result,
                "termination": self.termination,
                "white_name": self.white_name,
                "white_tag": self.white_tag,
                "black_name": self.black_name,
                "black_tag": self.black_tag,
            }

    def start(self, nnue_side: str, elo: int, nnue_ms: int, sf_ms: int) -> None:
        with self.lock:
            self.stop_flag = True
            self.match_id += 1
            mid = self.match_id
        time.sleep(0.25)
        with self.lock:
            self.stop_flag = False
            self.paused = False
            self.running = True
            self.stm = "w"
            self.fen = board_to_fen_pieces(START_BOARD)
            self.moves = []
            self.result = "*"
            self.termination = ""
            if nnue_side == "w":
                self.white_name = "FORGED NNUE (White)"
                self.white_tag = f"771 KB NNUE · {nnue_ms/1000:.1f}s"
                self.black_name = f"Stockfish 19 (Black)"
                self.black_tag = f"{elo} Elo · {sf_ms/1000:.2f}s"
            else:
                self.white_name = "Stockfish 19 (White)"
                self.white_tag = f"{elo} Elo · {sf_ms/1000:.2f}s"
                self.black_name = "FORGED NNUE (Black)"
                self.black_tag = f"771 KB NNUE · {nnue_ms/1000:.1f}s"
        threading.Thread(target=self._run_loop, args=(mid, nnue_side, elo, nnue_ms, sf_ms), daemon=True).start()

    def _run_loop(self, mid: int, nnue_side: str, elo: int, nnue_ms: int, sf_ms: int) -> None:
        sf_path = find_stockfish()
        nnue = UCIEngine([str(ENGINE_PATH), "--nnue", str(NNUE_PATH)], {"Hash": "128"})
        sf = UCIEngine([str(sf_path)], {"Threads": "2", "Hash": "64", "UCI_LimitStrength": "true", "UCI_Elo": str(elo)})
        uci_moves: List[str] = []
        cur_board = dict(START_BOARD)
        try:
            for ply in range(240):
                while True:
                    with self.lock:
                        if self.stop_flag or self.match_id != mid:
                            return
                        p = self.paused
                    if not p:
                        break
                    time.sleep(0.15)

                stm = "w" if ply % 2 == 0 else "b"
                legal, status = nnue.legal_and_status(uci_moves)
                if status != "playing":
                    with self.lock:
                        if self.match_id == mid:
                            self.termination = status
                            self.result = ("0-1" if stm == "w" else "1-0") if status == "checkmate" else "1/2-1/2"
                            self.running = False
                    return

                active = nnue if stm == nnue_side else sf
                mt = nnue_ms if stm == nnue_side else sf_ms
                uci, meta = active.go(uci_moves, mt)
                if uci not in legal:
                    with self.lock:
                        self.termination = f"illegal {uci}"
                        self.running = False
                    return

                uci_moves.append(uci)
                _, next_status = nnue.legal_and_status(uci_moves)
                san = uci_to_san(cur_board, uci, legal, suffix="#" if next_status == "checkmate" else "")
                cur_board = apply_uci(cur_board, uci)

                white_cp = None
                white_mate = None
                if meta["mate"] is not None:
                    white_mate = meta["mate"] if stm == "w" else -meta["mate"]
                elif meta["score_cp"] is not None:
                    white_cp = meta["score_cp"] if stm == "w" else -meta["score_cp"]

                with self.lock:
                    if self.match_id != mid:
                        return
                    self.fen = board_to_fen_pieces(cur_board)
                    self.stm = "b" if stm == "w" else "w"
                    self.moves.append({
                        "uci": uci,
                        "san": san,
                        "depth": meta["depth"],
                        "white_cp": white_cp,
                        "white_mate": white_mate,
                        "nps": meta["nps"],
                        "time_ms": meta["time_ms"],
                    })
                    if next_status != "playing":
                        self.termination = next_status
                        next_stm = "b" if stm == "w" else "w"
                        self.result = ("0-1" if next_stm == "w" else "1-0") if next_status == "checkmate" else "1/2-1/2"
                        self.running = False
                        return
        finally:
            nnue.close()
            sf.close()
            with self.lock:
                if self.match_id == mid:
                    self.running = False


ARENA = ArenaState()


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt: str, *args) -> None:
        return

    def _send(self, code: int, body: bytes, ctype: str) -> None:
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self) -> None:
        if self.path.split("?", 1)[0] == "/api/state":
            self._send(200, json.dumps(ARENA.snapshot()).encode("utf-8"), "application/json")
        else:
            self._send(200, HTML_PAGE.encode("utf-8"), "text/html; charset=utf-8")

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        payload = json.loads(self.rfile.read(length) or b"{}")
        p = self.path.split("?", 1)[0]
        if p == "/api/start":
            ARENA.start(
                nnue_side=str(payload.get("nnue_side", "b")) if payload.get("nnue_side") in ("w", "b") else "b",
                elo=max(1320, min(3190, int(payload.get("elo", 2882)))),
                nnue_ms=max(100, min(10000, int(payload.get("nnue_ms", 3000)))),
                sf_ms=max(100, min(5000, int(payload.get("sf_ms", 400)))),
            )
        elif p == "/api/pause":
            with ARENA.lock:
                ARENA.paused = not ARENA.paused
        elif p == "/api/stop":
            with ARENA.lock:
                ARENA.stop_flag = True
                ARENA.running = False
        self._send(200, json.dumps({"ok": True}).encode("utf-8"), "application/json")


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8095)
    ap.add_argument("--autostart", action="store_true")
    ap.add_argument("--nnue-side", choices=["w", "b"], default="b")
    ap.add_argument("--elo", type=int, default=2882)
    ap.add_argument("--nnue-ms", type=int, default=3000)
    ap.add_argument("--sf-ms", type=int, default=400)
    args = ap.parse_args()

    if args.autostart:
        ARENA.start(args.nnue_side, args.elo, args.nnue_ms, args.sf_ms)
    srv = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print(f"FORGED Live Arena running at http://127.0.0.1:{args.port}", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
