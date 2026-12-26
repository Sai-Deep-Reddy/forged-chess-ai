# FORGED Chess AI — Shared Technical Specification

All swarm workers (`data`, `engine`, `trainer`, `web`) MUST strictly follow this single source of truth so every component interoperates cleanly on the first try.

## Root Directory
`d:\Downloads\Try\chess-ai\`

```
chess-ai/
├── SPEC.md                 # This contract (do not modify without coordinator approval)
├── data/
│   ├── pgn_packer.cpp      # Fast C++ PGN -> PackedPos binary packer
│   ├── pgn_packer.exe
│   ├── positions.bin       # Training split (PackedPos records, no header)
│   ├── val.bin             # Held-out validation split (separate games, PackedPos)
│   └── stats.json          # Dataset summary (sources, games, positions, W/D/L)
├── engine/
│   ├── src/                # C++17 bitboard alpha-beta + NNUE UCI engine
│   └── engine.exe
├── trainer/
│   ├── train_nnue.cpp      # Fast multithreaded C++ NNUE trainer (from scratch)
│   ├── train_nnue.exe
│   └── match.py            # UCI match runner to benchmark NNUE vs PeSTO Elo
├── models/
│   ├── checkpoint.bin      # Resumable FP32 + Adam state
│   ├── nnue.bin            # Exported quantized INT16 NNU1 weights
│   └── train_log.csv       # Epoch metrics (train loss, val loss, time)
└── web/
    ├── server.py           # Python stdlib HTTP server bridging browser <-> engine.exe
    ├── index.html
    ├── styles.css
    └── app.js
```

## Build Environment (Windows)
- Compiler: `g++` at `C:\msys64\ucrt64\bin\g++.exe`
- Flags: `-std=c++17 -O3 -march=native -pthread -static` (verify `-static` links cleanly; if libwinpthread static fails, omit `-static` and ensure DLLs on PATH)
- Python: `python` (3.14, stdlib + `numpy` + `scipy` installed; NO `torch`, NO `python-chess`)
- Hardware: Intel Core i5-1235U (10 cores / 12 threads), 7.7 GB RAM, 55.9 GB free on `D:`

## 1. Binary Dataset Format (`PackedPos` — 36 bytes exact, little-endian)

No file header. Record count = `file_size_bytes / 36`.

```cpp
#pragma pack(push, 1)
struct PackedPos {
    uint8_t squares[32]; // 4 bits per square, sq = rank * 8 + file (a1=0, h1=7, a8=56, h8=63)
                         // even sq -> squares[sq >> 1] & 0x0F
                         // odd  sq -> (squares[sq >> 1] >> 4) & 0x0F
                         // Piece codes:
                         //   0 = empty
                         //   1 = White Pawn,   2 = White Knight, 3 = White Bishop
                         //   4 = White Rook,   5 = White Queen,  6 = White King
                         //   7 = Black Pawn,   8 = Black Knight, 9 = Black Bishop
                         //  10 = Black Rook,  11 = Black Queen, 12 = Black King
    uint8_t stm;         // 0 = White to move, 1 = Black to move
    uint8_t result;      // From WHITE's perspective: 0 = Black win, 1 = Draw, 2 = White win
    uint8_t ply;         // Half-move ply (0..255, capped at 255)
    uint8_t flags;       // bit0=WK castle, bit1=WQ castle, bit2=BK castle, bit3=BQ castle,
                         // bit4=is_quiet (1 if not in check and last move was not capture/promo)
};
#pragma pack(pop)
static_assert(sizeof(PackedPos) == 36, "PackedPos must be exactly 36 bytes");
```

Helper decode:
```cpp
inline int get_piece(const PackedPos& p, int sq) {
    return (sq & 1) ? (p.squares[sq >> 1] >> 4) : (p.squares[sq >> 1] & 0x0F);
}
// For piece code pc in 1..12:
//   color      = (pc >= 7) ? 1 : 0;      // 0=White, 1=Black
//   piece_type = (pc - 1) % 6;           // 0=P, 1=N, 2=B, 3=R, 4=Q, 5=K
```

## 2. NNUE Architecture & Quantized Weights (`NNU1` — `models/nnue.bin`)

Dual-perspective incremental NNUE: **`(768 -> 512) x 2 -> 1`** with **SCReLU** activation.

### Feature Indexing
```cpp
// color: 0=White, 1=Black; piece_type: 0=P..5=K; sq: 0=a1..63=h8
inline int feature_index(int color, int piece_type, int sq, int perspective) {
    int rel_color = (perspective == 0) ? color : (color ^ 1);
    int rel_sq    = (perspective == 0) ? sq    : (sq ^ 56); // flip rank vertically
    return rel_color * 384 + piece_type * 64 + rel_sq;      // 0..767
}
```

### Forward Pass (Float, used in Trainer)
- `acc[0][h] = ft_b[h] + sum(ft_w[feat_white * 512 + h])`
- `acc[1][h] = ft_b[h] + sum(ft_w[feat_black * 512 + h])`
- `us = acc[stm]`, `them = acc[stm ^ 1]`
- `screlu(x) = pow(clamp(x, 0.0f, 1.0f), 2)`
- `raw_out = out_b + sum_h(screlu(us[h]) * out_w[h] + screlu(them[h]) * out_w[512 + h])`
- `score_cp = raw_out * eval_scale` (with `eval_scale = 400.0f`)
- Probability for training loss: `p = 1.0f / (1.0f + exp(-raw_out))` (i.e. `sigmoid(score_cp / 400.0f)`)
- Target from `stm` perspective: `y_white = result * 0.5f; target = (stm == 0) ? y_white : (1.0f - y_white)`

### Quantized Binary File Format (`models/nnue.bin`, little-endian)
Total exact size: `32 + (768 * 512 + 512 + 1024) * 2 + 4 = 789,540 bytes` (~0.75 MB).

Header (32 bytes):
```cpp
#pragma pack(push, 1)
struct NNUEHeader {
    char magic[4];        // "NNU1"
    uint32_t version;     // 1
    uint32_t input_size;  // 768
    uint32_t hidden_size; // 512
    int32_t qa;           // 255
    int32_t qb;           // 64
    int32_t eval_scale;   // 400
    uint32_t reserved;    // 0
};
#pragma pack(pop)
static_assert(sizeof(NNUEHeader) == 32, "NNUEHeader must be 32 bytes");
```
Payload immediately after header:
1. `int16_t ft_weights[768 * 512]` — row-major `ft_weights[feature_idx * 512 + h]`, quantized as `round(w * QA)` clamped to `[-32767, 32767]`
2. `int16_t ft_bias[512]` — quantized as `round(b * QA)` clamped to `[-32767, 32767]`
3. `int16_t out_weights[1024]` — `[0..511]` for `us`, `[512..1023]` for `them`, quantized as `round(w * QB)` clamped to `[-32767, 32767]`
4. `int32_t out_bias` — quantized as `round(b * QA * QB)`

### Exact Integer Inference Math (used in Engine)
```cpp
int64_t sum = 0;
for (int i = 0; i < 512; ++i) {
    int32_t u = std::clamp<int32_t>(us[i], 0, QA);
    sum += int64_t(u * u) * out_weights[i];
}
for (int i = 0; i < 512; ++i) {
    int32_t t = std::clamp<int32_t>(them[i], 0, QA);
    sum += int64_t(t * t) * out_weights[512 + i];
}
// sum is scaled by QA * QA * QB; dividing by QA gives scale QA * QB
int64_t scaled = sum / QA + int64_t(out_bias);
int score_cp = static_cast<int>((scaled * eval_scale) / (int64_t(QA) * int64_t(QB)));
```

## 3. Engine CLI & UCI Interface (`engine/engine.exe`)
- Command-line flags:
  - `--nnue <path>` : Load NNUE weights from `<path>` at startup (if omitted, automatically tries `models/nnue.bin` relative to executable or cwd, falling back cleanly to PeSTO PST if missing)
  - `--pesto` : Force PeSTO piece-square evaluation (ignore NNUE file)
- UCI options:
  - `Hash` (spin, default `64`, min `1`, max `512`)
  - `EvalFile` (string, default `models/nnue.bin`)
  - `UseNNUE` (check, default `true` when NNUE loaded else `false`)
- UCI commands:
  - `uci`, `isready`, `ucinewgame`, `setoption name <X> value <Y>`
  - `position startpos [moves ...]` and `position fen <6-field-fen> [moves ...]`
  - `go [depth N] [movetime MS] [wtime MS] [btime MS] [winc MS] [binc MS]`
  - `stop`, `quit`
  - Custom helper commands (handy for debugging/server):
    - `perft <depth>` : Prints per-move counts and `Nodes searched: <N>`
    - `eval` : Prints static evaluation in centipawns (from side-to-move) and active evaluator name (`NNUE` or `PeSTO`)
    - `d` : Prints ASCII board and FEN
    - `legal` : Prints space-separated legal UCI moves (or `none`) and game status line `status: <playing|checkmate|stalemate|draw_50|draw_rep|draw_material>`
- On `go`, emit standard `info depth <d> score cp <s> [or mate <m>] nodes <n> nps <nps> time <ms> pv <moves...>` and finish with `bestmove <uci>`.
- Always flush stdout immediately after every response.

## 4. Ownership Boundaries (No File Conflicts)
- `data` worker owns: `d:\Downloads\Try\chess-ai\data\*`
- `engine` worker owns: `d:\Downloads\Try\chess-ai\engine\*`
- `trainer` worker owns: `d:\Downloads\Try\chess-ai\trainer\*` (and later writes `models\*` when running training)
- `web` worker owns: `d:\Downloads\Try\chess-ai\web\*`
