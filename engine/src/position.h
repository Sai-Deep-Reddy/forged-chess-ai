#pragma once

#include "bitboard.h"
#include "nnue.h"
#include "types.h"

#include <string>

namespace chess {

constexpr const char* START_FEN = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

struct StateInfo {
    uint8_t castling;
    int8_t ep_sq;
    uint16_t halfmove;
    Piece captured;
    uint64_t hash;
    Move move;
    bool used_nnue;
};

class Position {
public:
    Bitboard pieces[2][6];
    Bitboard occ[2];
    Bitboard occ_all;
    Piece mailbox[64];

    Color stm = WHITE;
    uint8_t castling = 0;
    int ep_sq = -1;
    int halfmove = 0;
    int fullmove = 1;
    uint64_t hash = 0;

    int game_ply = 0;
    StateInfo history[MAX_GAME_PLY];

    // Incremental NNUE accumulator stack (allocated only when needed)
    const NNUE* nnue = nullptr;
    bool track_nnue = false;
    int acc_ply = 0;
    Accumulator* acc_stack = nullptr;

    Position();
    ~Position();

    // Non-copyable to keep accumulator stack simple (we only need one Position per engine)
    Position(const Position&) = delete;
    Position& operator=(const Position&) = delete;

    void attach_nnue(const NNUE* n, bool enable);
    void refresh_nnue();
    const Accumulator& current_acc() const { return acc_stack[acc_ply]; }

    void clear();
    bool set_fen(const std::string& fen);
    std::string to_fen() const;
    std::string ascii() const;

    uint64_t compute_hash() const;

    inline Piece piece_on(int sq) const { return mailbox[sq]; }
    inline int king_sq(Color c) const { return lsb(pieces[c][KING]); }
    inline bool has_non_pawn_material(Color c) const {
        return (pieces[c][KNIGHT] | pieces[c][BISHOP] | pieces[c][ROOK] | pieces[c][QUEEN]) != 0;
    }

    bool is_attacked(int sq, Color by) const;
    inline bool in_check(Color c) const { return is_attacked(king_sq(c), ~c); }
    inline bool in_check() const { return in_check(stm); }

    bool make_move(Move m);
    void unmake_move(Move m);

    void make_null();
    void unmake_null();

    bool is_repetition(int count_needed = 2) const;
    bool is_insufficient_material() const;
    GameStatus game_status(bool has_legal_moves) const;

    Move parse_uci_move(const std::string& uci) const;

private:
    void put_piece(Piece p, int sq);
    void remove_piece(int sq);
    void move_piece(int from, int to);
    void ensure_acc_stack();
};

} // namespace chess
