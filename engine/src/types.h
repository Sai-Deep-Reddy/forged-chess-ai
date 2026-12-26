#pragma once

#include <cstdint>
#include <string>
#include <algorithm>

namespace chess {

using Bitboard = uint64_t;

enum Color : int {
    WHITE = 0,
    BLACK = 1,
    NO_COLOR = 2
};

constexpr Color operator~(Color c) { return Color(c ^ 1); }

enum PieceType : int {
    PAWN = 0,
    KNIGHT = 1,
    BISHOP = 2,
    ROOK = 3,
    QUEEN = 4,
    KING = 5,
    NO_PIECE_TYPE = 6
};

// Piece encoding: color * 6 + piece_type (0..11), 12 = EMPTY
enum Piece : int {
    WP = 0, WN = 1, WB = 2, WR = 3, WQ = 4, WK = 5,
    BP = 6, BN = 7, BB = 8, BR = 9, BQ = 10, BK = 11,
    NO_PIECE = 12
};

constexpr Piece make_piece(Color c, PieceType pt) {
    return Piece(c * 6 + pt);
}

constexpr Color piece_color(Piece p) {
    return (p < 6) ? WHITE : (p < 12 ? BLACK : NO_COLOR);
}

constexpr PieceType piece_type(Piece p) {
    return (p < 12) ? PieceType(p % 6) : NO_PIECE_TYPE;
}

constexpr int MAX_PLY = 128;
constexpr int MAX_GAME_PLY = 1024;

constexpr int INF = 32000;
constexpr int MATE = 31000;
constexpr int MATE_THRESHOLD = 30000;

inline int rank_of(int sq) { return sq >> 3; }
inline int file_of(int sq) { return sq & 7; }
inline int make_sq(int file, int rank) { return (rank << 3) | file; }
inline int flip_rank(int sq) { return sq ^ 56; }

inline int popcount(Bitboard b) {
    return __builtin_popcountll(b);
}

inline int lsb(Bitboard b) {
    return __builtin_ctzll(b);
}

inline int pop_lsb(Bitboard& b) {
    int sq = __builtin_ctzll(b);
    b &= b - 1;
    return sq;
}

inline Bitboard sq_bb(int sq) {
    return Bitboard(1) << sq;
}

// Castling rights bits
enum CastleRight : uint8_t {
    WK_CASTLE = 1,
    WQ_CASTLE = 2,
    BK_CASTLE = 4,
    BQ_CASTLE = 8
};

// Move encoding (uint32_t):
// bits  0..5 : from square (0..63)
// bits  6..11: to square (0..63)
// bits 12..14: promotion piece type (0 = none, 1=N, 2=B, 3=R, 4=Q)
// bits 15..17: flags (0=normal, 1=ep, 2=castle, 3=double_pawn_push)
enum MoveFlag : uint32_t {
    MF_NONE = 0,
    MF_EP = 1,
    MF_CASTLE = 2,
    MF_DOUBLE_PUSH = 3
};

using Move = uint32_t;
constexpr Move MOVE_NONE = 0;

constexpr Move make_move(int from, int to, int promo = 0, MoveFlag flag = MF_NONE) {
    return Move(from) | (Move(to) << 6) | (Move(promo) << 12) | (Move(flag) << 15);
}

constexpr int move_from(Move m) { return int(m & 0x3F); }
constexpr int move_to(Move m) { return int((m >> 6) & 0x3F); }
constexpr int move_promo(Move m) { return int((m >> 12) & 0x7); }
constexpr MoveFlag move_flag(Move m) { return MoveFlag((m >> 15) & 0x7); }

inline std::string sq_to_str(int sq) {
    std::string s;
    s.push_back(char('a' + file_of(sq)));
    s.push_back(char('1' + rank_of(sq)));
    return s;
}

inline int str_to_sq(const std::string& s, size_t off = 0) {
    if (s.size() < off + 2) return -1;
    char f = s[off];
    char r = s[off + 1];
    if (f < 'a' || f > 'h' || r < '1' || r > '8') return -1;
    return make_sq(f - 'a', r - '1');
}

inline std::string move_to_uci(Move m) {
    if (m == MOVE_NONE) return "0000";
    std::string s = sq_to_str(move_from(m)) + sq_to_str(move_to(m));
    int promo = move_promo(m);
    if (promo) {
        constexpr char pchars[] = " pnbrqk";
        s.push_back(pchars[promo]);
    }
    return s;
}

enum class GameStatus {
    PLAYING,
    CHECKMATE,
    STALEMATE,
    DRAW_50,
    DRAW_REP,
    DRAW_MATERIAL
};

inline const char* status_to_str(GameStatus st) {
    switch (st) {
        case GameStatus::PLAYING: return "playing";
        case GameStatus::CHECKMATE: return "checkmate";
        case GameStatus::STALEMATE: return "stalemate";
        case GameStatus::DRAW_50: return "draw_50";
        case GameStatus::DRAW_REP: return "draw_rep";
        case GameStatus::DRAW_MATERIAL: return "draw_material";
    }
    return "playing";
}

} // namespace chess
