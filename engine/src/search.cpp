#include "search.h"
#include "eval.h"
#include "movegen.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>

namespace chess {

namespace {

constexpr int MVV_VAL[7] = { 100, 320, 330, 500, 900, 20000, 0 };

inline bool is_capture_move(const Position& pos, Move m) {
    return pos.piece_on(move_to(m)) != NO_PIECE || move_flag(m) == MF_EP;
}

inline int capture_victim_val(const Position& pos, Move m) {
    if (move_flag(m) == MF_EP) return MVV_VAL[PAWN];
    Piece cap = pos.piece_on(move_to(m));
    return (cap != NO_PIECE) ? MVV_VAL[piece_type(cap)] : 0;
}

inline int attacker_val(const Position& pos, Move m) {
    Piece a = pos.piece_on(move_from(m));
    return (a != NO_PIECE) ? MVV_VAL[piece_type(a)] : 0;
}

void pick_best_move(MoveList& list, int scores[256], int start_idx) {
    int best_idx = start_idx;
    int best_score = scores[start_idx];
    for (int i = start_idx + 1; i < list.count; ++i) {
        if (scores[i] > best_score) {
            best_score = scores[i];
            best_idx = i;
        }
    }
    if (best_idx != start_idx) {
        std::swap(list.moves[start_idx], list.moves[best_idx]);
        std::swap(scores[start_idx], scores[best_idx]);
    }
}

uint64_t perft_inner(Position& pos, int depth) {
    if (depth == 0) return 1;
    MoveList list;
    generate_pseudo_legal(pos, list, false);
    uint64_t nodes = 0;

    if (depth == 1) {
        for (int i = 0; i < list.count; ++i) {
            if (pos.make_move(list.moves[i])) {
                ++nodes;
                pos.unmake_move(list.moves[i]);
            }
        }
        return nodes;
    }

    for (int i = 0; i < list.count; ++i) {
        if (pos.make_move(list.moves[i])) {
            nodes += perft_inner(pos, depth - 1);
            pos.unmake_move(list.moves[i]);
        }
    }
    return nodes;
}

} // namespace

Searcher::Searcher() : tt_(64) {
    reset_heuristics();
    for (int d = 0; d < MAX_PLY; ++d) {
        for (int m = 0; m < 64; ++m) {
            if (d == 0 || m == 0) {
                lmr_table_[d][m] = 0;
            } else {
                lmr_table_[d][m] = std::max(0, static_cast<int>(0.75 + std::log(d) * std::log(m) / 2.25));
            }
        }
    }
}

void Searcher::reset_heuristics() {
    std::memset(killers_, 0, sizeof(killers_));
    std::memset(history_, 0, sizeof(history_));
    std::memset(pv_table_, 0, sizeof(pv_table_));
    std::memset(pv_len_, 0, sizeof(pv_len_));
}

int64_t Searcher::elapsed_ms() const {
    auto now = std::chrono::steady_clock::now();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now - start_time_).count();
}

void Searcher::check_time() {
    if (hard_limit_ms_ >= 0 && elapsed_ms() >= hard_limit_ms_) {
        stop_flag_.store(true, std::memory_order_relaxed);
    }
}

void Searcher::score_moves(const Position& pos, const MoveList& list, int scores[256], Move tt_move, int ply) const {
    Move k0 = (ply < MAX_PLY) ? killers_[ply][0] : MOVE_NONE;
    Move k1 = (ply < MAX_PLY) ? killers_[ply][1] : MOVE_NONE;

    for (int i = 0; i < list.count; ++i) {
        Move m = list.moves[i];
        if (m == tt_move) {
            scores[i] = 10000000;
        } else if (is_capture_move(pos, m)) {
            int promo = move_promo(m);
            int promo_bonus = promo ? MVV_VAL[promo] * 4 : 0;
            scores[i] = 1000000 + capture_victim_val(pos, m) * 16 - attacker_val(pos, m) + promo_bonus;
        } else if (move_promo(m)) {
            scores[i] = 950000 + MVV_VAL[move_promo(m)];
        } else if (m == k0) {
            scores[i] = 900000;
        } else if (m == k1) {
            scores[i] = 890000;
        } else {
            scores[i] = history_[pos.stm][move_from(m)][move_to(m)];
        }
    }
}

void Searcher::update_history(Color stm, Move m, int bonus) {
    int& entry = history_[stm][move_from(m)][move_to(m)];
    int clamped = std::clamp(bonus, -400, 400);
    entry += clamped - entry * std::abs(clamped) / 16384;
}

void Searcher::emit_info(int depth, int score, const Move* pv, int pv_len) const {
    int64_t ms = elapsed_ms();
    uint64_t nps = (ms > 0) ? (nodes_ * 1000ULL / static_cast<uint64_t>(ms)) : nodes_;

    std::cout << "info depth " << depth;
    if (score >= MATE_THRESHOLD) {
        int mate_plies = MATE - score;
        int mate_moves = (mate_plies + 1) / 2;
        std::cout << " score mate " << mate_moves;
    } else if (score <= -MATE_THRESHOLD) {
        int mate_plies = MATE + score;
        int mate_moves = -((mate_plies + 1) / 2);
        std::cout << " score mate " << mate_moves;
    } else {
        std::cout << " score cp " << score;
    }
    std::cout << " nodes " << nodes_
              << " nps " << nps
              << " time " << ms
              << " hashfull " << tt_.hashfull();
    if (pv_len > 0) {
        std::cout << " pv";
        for (int i = 0; i < pv_len; ++i) {
            std::cout << ' ' << move_to_uci(pv[i]);
        }
    }
    std::cout << '\n' << std::flush;
}

int Searcher::qsearch(Position& pos, int alpha, int beta, int ply) {
    if ((nodes_ & 2047) == 0) check_time();
    if (stop_flag_.load(std::memory_order_relaxed)) return 0;

    if (ply >= MAX_PLY - 1) {
        return evaluate(pos, nnue_, use_nnue_);
    }

    if (pos.halfmove >= 100 || pos.is_repetition(2) || pos.is_insufficient_material()) {
        return 0;
    }

    bool in_chk = pos.in_check();
    int stand_pat = -INF;

    if (!in_chk) {
        stand_pat = evaluate(pos, nnue_, use_nnue_);
        if (stand_pat >= beta) return beta;
        if (stand_pat > alpha) alpha = stand_pat;
    }

    MoveList list;
    generate_pseudo_legal(pos, list, !in_chk);
    int scores[256];
    score_moves(pos, list, scores, MOVE_NONE, ply);

    int legal_moves = 0;

    for (int i = 0; i < list.count; ++i) {
        pick_best_move(list, scores, i);
        Move m = list.moves[i];

        // Delta pruning (skip hopeless captures when not in check)
        if (!in_chk && move_promo(m) == 0) {
            int gain = capture_victim_val(pos, m) + 200;
            if (stand_pat + gain < alpha) continue;
        }

        if (!pos.make_move(m)) continue;
        nodes_++;
        legal_moves++;

        int score = -qsearch(pos, -beta, -alpha, ply + 1);
        pos.unmake_move(m);

        if (stop_flag_.load(std::memory_order_relaxed)) return 0;

        if (score >= beta) return beta;
        if (score > alpha) alpha = score;
    }

    if (in_chk && legal_moves == 0) {
        return -MATE + ply;
    }
    return alpha;
}

int Searcher::alpha_beta(Position& pos, int depth, int alpha, int beta, int ply, bool pv_node, bool allow_null) {
    pv_len_[ply] = 0;

    if ((nodes_ & 2047) == 0) check_time();
    if (stop_flag_.load(std::memory_order_relaxed)) return 0;

    if (ply >= MAX_PLY - 1) {
        return evaluate(pos, nnue_, use_nnue_);
    }

    // Draw checks (not at root so root still emits a legal move)
    if (ply > 0) {
        if (pos.halfmove >= 100 || pos.is_repetition(2) || pos.is_insufficient_material()) {
            return 0;
        }
        // Mate distance pruning
        alpha = std::max(alpha, -MATE + ply);
        beta = std::min(beta, MATE - ply - 1);
        if (alpha >= beta) return alpha;
    }

    bool in_chk = pos.in_check();
    // Check extension
    if (in_chk && depth < MAX_PLY - 2) {
        depth++;
    }

    if (depth <= 0) {
        return qsearch(pos, alpha, beta, ply);
    }

    int orig_alpha = alpha;
    Move tt_move = MOVE_NONE;
    TTEntry tte{};
    if (tt_.probe(pos.hash, tte)) {
        tt_move = tte.move;
        if (!pv_node && ply > 0 && tte.depth >= depth) {
            int tt_score = score_from_tt(tte.score, ply);
            uint8_t flag = tte.flag_gen & 0x3;
            if (flag == TT_EXACT) return tt_score;
            if (flag == TT_ALPHA && tt_score <= alpha) return alpha;
            if (flag == TT_BETA && tt_score >= beta) return beta;
        }
    }

    int static_eval = in_chk ? -INF : evaluate(pos, nnue_, use_nnue_);

    // Reverse Futility Pruning (static null-move pruning)
    if (!pv_node && !in_chk && ply > 0 && depth <= 6 && beta < MATE_THRESHOLD && beta > -MATE_THRESHOLD) {
        int margin = 85 * depth;
        if (static_eval - margin >= beta) {
            return static_eval;
        }
    }

    // Null-Move Pruning (avoid in zugzwang/endgames & check)
    if (!pv_node && !in_chk && allow_null && ply > 0 && depth >= 3 &&
        static_eval >= beta && pos.has_non_pawn_material(pos.stm) &&
        beta < MATE_THRESHOLD && beta > -MATE_THRESHOLD) {
        int R = 3 + depth / 6;
        pos.make_null();
        nodes_++;
        int score = -alpha_beta(pos, depth - 1 - R, -beta, -beta + 1, ply + 1, false, false);
        pos.unmake_null();
        if (stop_flag_.load(std::memory_order_relaxed)) return 0;
        if (score >= beta && score < MATE_THRESHOLD) {
            return beta;
        }
    }

    MoveList list;
    generate_pseudo_legal(pos, list, false);
    int scores[256];
    score_moves(pos, list, scores, tt_move, ply);

    int legal_moves = 0;
    int best_score = -INF;
    Move best_move = MOVE_NONE;
    Color us = pos.stm;

    for (int i = 0; i < list.count; ++i) {
        pick_best_move(list, scores, i);
        Move m = list.moves[i];
        bool is_cap = is_capture_move(pos, m);
        int promo = move_promo(m);
        bool is_quiet = !is_cap && promo == 0;

        if (!pos.make_move(m)) continue;
        nodes_++;
        legal_moves++;

        bool gives_check = pos.in_check();

        // Futility pruning for quiet non-checking moves near leaves
        if (!pv_node && !in_chk && !gives_check && is_quiet && legal_moves > 1 &&
            depth <= 2 && alpha > -MATE_THRESHOLD && alpha < MATE_THRESHOLD) {
            int fmargin = (depth == 1) ? 160 : 320;
            if (static_eval + fmargin <= alpha) {
                pos.unmake_move(m);
                continue;
            }
        }

        int score;
        if (legal_moves == 1) {
            score = -alpha_beta(pos, depth - 1, -beta, -alpha, ply + 1, pv_node, true);
        } else {
            int reduction = 0;
            if (depth >= 3 && legal_moves >= 4 && is_quiet && !in_chk && !gives_check) {
                int d_idx = std::min(depth, MAX_PLY - 1);
                int m_idx = std::min(legal_moves, 63);
                reduction = lmr_table_[d_idx][m_idx];
                if (pv_node && reduction > 0) reduction--;
                if (m == killers_[ply][0] || m == killers_[ply][1]) reduction = std::max(0, reduction - 1);
                reduction = std::min(reduction, depth - 2);
                if (reduction < 0) reduction = 0;
            }

            // PVS zero-window search (with LMR if applicable)
            score = -alpha_beta(pos, depth - 1 - reduction, -alpha - 1, -alpha, ply + 1, false, true);

            // Re-search at full depth with zero window if LMR failed high
            if (reduction > 0 && score > alpha && !stop_flag_.load(std::memory_order_relaxed)) {
                score = -alpha_beta(pos, depth - 1, -alpha - 1, -alpha, ply + 1, false, true);
            }
            // Full window re-search on PV nodes if it beats alpha
            if (pv_node && score > alpha && score < beta && !stop_flag_.load(std::memory_order_relaxed)) {
                score = -alpha_beta(pos, depth - 1, -beta, -alpha, ply + 1, true, true);
            }
        }

        pos.unmake_move(m);

        if (stop_flag_.load(std::memory_order_relaxed)) return 0;

        if (score > best_score) {
            best_score = score;
            best_move = m;
            if (score > alpha) {
                alpha = score;
                // Update triangular PV table
                pv_table_[ply][0] = m;
                int child_len = pv_len_[ply + 1];
                std::memcpy(&pv_table_[ply][1], &pv_table_[ply + 1][0], child_len * sizeof(Move));
                pv_len_[ply] = child_len + 1;

                if (score >= beta) {
                    if (is_quiet) {
                        if (killers_[ply][0] != m) {
                            killers_[ply][1] = killers_[ply][0];
                            killers_[ply][0] = m;
                        }
                        update_history(us, m, depth * depth);
                    }
                    break;
                }
            }
        } else if (is_quiet) {
            // Mild history penalty for quiet moves that didn't beat best
            update_history(us, m, -depth);
        }
    }

    if (legal_moves == 0) {
        return in_chk ? (-MATE + ply) : 0;
    }

    TTFlag flag = TT_EXACT;
    if (best_score <= orig_alpha) flag = TT_ALPHA;
    else if (best_score >= beta) flag = TT_BETA;
    tt_.store(pos.hash, best_move, best_score, depth, flag, ply);

    return best_score;
}

SearchResult Searcher::search(Position& pos, const SearchLimits& limits, const NNUE* nnue, bool use_nnue) {
    SearchResult res{};
    nnue_ = nnue;
    use_nnue_ = use_nnue && nnue != nullptr && nnue->is_loaded();
    stop_flag_.store(false, std::memory_order_relaxed);
    nodes_ = 0;
    start_time_ = std::chrono::steady_clock::now();

    if (limits.movetime_ms >= 0) {
        int64_t safe = std::max<int64_t>(1, limits.movetime_ms - 15);
        hard_limit_ms_ = safe;
        soft_limit_ms_ = safe;
    } else {
        hard_limit_ms_ = limits.hard_limit_ms;
        soft_limit_ms_ = limits.soft_limit_ms;
    }

    tt_.new_search();
    std::memset(pv_len_, 0, sizeof(pv_len_));
    // Age history slightly instead of clearing completely
    for (int c = 0; c < 2; ++c) {
        for (int f = 0; f < 64; ++f) {
            for (int t = 0; t < 64; ++t) {
                history_[c][f][t] /= 2;
            }
        }
    }

    // Ensure NNUE accumulator matches root position
    if (use_nnue_) {
        pos.attach_nnue(nnue_, true);
    } else {
        pos.attach_nnue(nnue_, false);
    }

    // Guarantee a legal fallback move if any exist
    MoveList root_legal;
    generate_legal(pos, root_legal);
    if (root_legal.count == 0) {
        res.best_move = MOVE_NONE;
        res.elapsed_ms = elapsed_ms();
        return res;
    }
    res.best_move = root_legal.moves[0];
    res.pv[0] = root_legal.moves[0];
    res.pv_len = 1;

    int max_depth = std::clamp(limits.depth, 1, MAX_PLY - 2);
    int prev_score = 0;

    for (int d = 1; d <= max_depth; ++d) {
        int score = 0;
        if (d < 4 || std::abs(prev_score) >= MATE_THRESHOLD - 100) {
            score = alpha_beta(pos, d, -INF, INF, 0, true, true);
        } else {
            int delta = 25;
            int alpha = std::max(-INF, prev_score - delta);
            int beta = std::min(INF, prev_score + delta);
            for (;;) {
                score = alpha_beta(pos, d, alpha, beta, 0, true, true);
                if (stop_flag_.load(std::memory_order_relaxed)) break;
                if (score <= alpha) {
                    beta = (alpha + beta) / 2;
                    alpha = std::max(-INF, score - delta);
                } else if (score >= beta) {
                    beta = std::min(INF, score + delta);
                } else {
                    break;
                }
                delta = delta * 2;
                if (delta > 1000) {
                    alpha = -INF;
                    beta = INF;
                }
            }
        }

        if (stop_flag_.load(std::memory_order_relaxed)) break;

        prev_score = score;
        res.score = score;
        res.depth = d;
        res.nodes = nodes_;
        res.elapsed_ms = elapsed_ms();
        if (pv_len_[0] > 0) {
            res.best_move = pv_table_[0][0];
            res.pv_len = pv_len_[0];
            std::memcpy(res.pv, pv_table_[0], pv_len_[0] * sizeof(Move));
        }

        emit_info(d, score, res.pv, res.pv_len);

        // Stop early on forced mate found comfortably or soft time limit reached
        if (soft_limit_ms_ >= 0 && elapsed_ms() >= soft_limit_ms_) break;
        if (!limits.infinite && std::abs(score) >= MATE_THRESHOLD && d >= 4) {
            int mate_plies = MATE - std::abs(score);
            if (d >= mate_plies + 2) break;
        }
    }

    res.nodes = nodes_;
    res.elapsed_ms = elapsed_ms();
    return res;
}

uint64_t Searcher::perft(Position& pos, int depth, bool print_divide) {
    bool saved_track = pos.track_nnue;
    pos.track_nnue = false;

    uint64_t total = 0;
    MoveList list;
    generate_pseudo_legal(pos, list, false);

    for (int i = 0; i < list.count; ++i) {
        Move m = list.moves[i];
        if (!pos.make_move(m)) continue;
        uint64_t sub = perft_inner(pos, depth - 1);
        pos.unmake_move(m);
        total += sub;
        if (print_divide) {
            std::cout << move_to_uci(m) << ": " << sub << '\n';
        }
    }

    pos.track_nnue = saved_track;
    std::cout << "Nodes searched: " << total << '\n' << std::flush;
    return total;
}

} // namespace chess
