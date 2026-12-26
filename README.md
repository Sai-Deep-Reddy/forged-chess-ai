# FORGED Chess AI — From-Scratch NNUE Engine

A dual-perspective **`(768 -> 512) x 2 -> 1` SCReLU NNUE** chess engine built completely from scratch in **C++17** and trained on **15.7 million quiet Grandmaster & Lichess Elite positions** (zero pretrained weights, zero Stockfish labels), paired with a polished zero-dependency chess web UI.

## Highlights

- **C++17 Bitboard Engine (`engine/src/`):** Legal move generation verified with exact `perft` counts (`startpos d5 = 4,865,609`, `Kiwipete d4 = 4,085,603`, `EP pin d5 = 674,624`, `Promotion d4 = 422,333`), Zobrist TT, iterative deepening, PVS alpha-beta, quiescence search, null-move pruning, LMR, killers/history, and incremental dual-perspective NNUE inference.
- **Trained From Scratch (`trainer/train_nnue.cpp` -> `models/nnue.bin`):**
  - Dataset: **524,308 deduplicated games** (50 PGN Mentor GM collections + Lichess Elite `2020-08`) -> **15,707,043** training + **270,681** held-out validation quiet positions (`data/stats.json`).
  - Final model: **`789,540` bytes (~771 KB)** quantized INT16 `NNU1` weights (`val_loss: 0.2109 -> 0.1790`, `val_acc: 50.9% -> 65.24%`).
  - Learned piece values from pure game outcomes: `startpos +27 cp`, `N +313 cp`, `B +400 cp`, `R +339 cp`, `Q +896 cp`.
- **Benchmark (`trainer/match.py`):** Includes a built-in **PeSTO** (Piece-Square Tables Only) baseline for direct comparison inside the same engine.
- **Playable Web App (`web/`):** Dark slate + warm brass interface with click/drag-and-drop, inline SVG Staunton pieces, maximize/fit mode, quick side toolbar, move-history navigation (`|< < > >|` + clickable moves + arrow keys), SVG hint arrows, live eval bar, telemetry, **Trained NNUE / PeSTO** toggle, and Watch (AI vs AI) mode.

## Run Locally

```bash
# Build C++ engine (Windows MSYS2 / Linux g++)
g++ -std=c++17 -O3 -march=native -pthread engine/src/*.cpp -o engine/engine.exe

# Start web server (http://127.0.0.1:8090)
python web/server.py --port 8090
```

## Vercel Deployment

- Static frontend served from `public/` (copied from `web/` by `build.sh`).
- Serverless Python API (`api/index.py`) compiles/executes the C++17 engine (`api/engine`) against `models/nnue.bin` (`771 KB`).
