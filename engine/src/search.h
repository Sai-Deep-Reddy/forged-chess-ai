#pragma once

#include "movegen.h"
#include "nnue.h"
#include "position.h"
#include "tt.h"
#include "types.h"

#include <atomic>
#include <chrono>
#include <cstdint>

namespace chess {

struct SearchLimits {
    int depth = MAX_PLY;
    int64_t movetime_ms = -1;
    int64_t soft_limit_ms = -1;
    int64_t hard_limit_ms = -1;
    bool infinite = false;
};

struct SearchResult {
    Move best_move = MOVE_NONE;
    int score = 0;
    int depth = 0;
    uint64_t nodes = 0;
    int64_t elapsed_ms = 0;
    Move pv[MAX_PLY];
    int pv_len = 0;
};

class Searcher {
public:
    Searcher();

    void set_hash_mb(size_t mb) { tt_.resize(mb); }
    void clear_tt() { tt_.clear(); }
    void reset_heuristics();

    void request_stop() { stop_flag_.store(true, std::memory_order_relaxed); }
    bool is_stopped() const { return stop_flag_.load(std::memory_order_relaxed); }

    SearchResult search(Position& pos, const SearchLimits& limits, const NNUE* nnue, bool use_nnue);

    uint64_t perft(Position& pos, int depth, bool print_divide = true);

private:
    int alpha_beta(Position& pos, int depth, int alpha, int beta, int ply, bool pv_node, bool allow_null);
    int qsearch(Position& pos, int alpha, int beta, int ply);

    void check_time();
    int64_t elapsed_ms() const;
    void score_moves(const Position& pos, const MoveList& list, int scores[256], Move tt_move, int ply) const;
    void update_history(Color stm, Move m, int bonus);
    void emit_info(int depth, int score, const Move* pv, int pv_len) const;

    TranspositionTable tt_;
    const NNUE* nnue_ = nullptr;
    bool use_nnue_ = false;

    std::atomic<bool> stop_flag_{false};
    int64_t hard_limit_ms_ = -1;
    int64_t soft_limit_ms_ = -1;
    std::chrono::steady_clock::time_point start_time_;

    uint64_t nodes_ = 0;
    Move killers_[MAX_PLY][2];
    int history_[2][64][64];
    Move pv_table_[MAX_PLY][MAX_PLY];
    int pv_len_[MAX_PLY];
    int lmr_table_[MAX_PLY][64];
};

} // namespace chess
