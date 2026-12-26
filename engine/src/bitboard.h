#pragma once

#include "types.h"

namespace chess {

constexpr Bitboard FILE_A = 0x0101010101010101ULL;
constexpr Bitboard FILE_B = FILE_A << 1;
constexpr Bitboard FILE_G = FILE_A << 6;
constexpr Bitboard FILE_H = FILE_A << 7;
constexpr Bitboard NOT_FILE_A = ~FILE_A;
constexpr Bitboard NOT_FILE_H = ~FILE_H;
constexpr Bitboard NOT_FILE_AB = ~(FILE_A | FILE_B);
constexpr Bitboard NOT_FILE_GH = ~(FILE_G | FILE_H);

constexpr Bitboard RANK_1 = 0xFFULL;
constexpr Bitboard RANK_2 = RANK_1 << 8;
constexpr Bitboard RANK_3 = RANK_1 << 16;
constexpr Bitboard RANK_4 = RANK_1 << 24;
constexpr Bitboard RANK_5 = RANK_1 << 32;
constexpr Bitboard RANK_6 = RANK_1 << 40;
constexpr Bitboard RANK_7 = RANK_1 << 48;
constexpr Bitboard RANK_8 = RANK_1 << 56;

struct Magic {
    Bitboard* attacks;
    Bitboard mask;
    uint64_t magic;
    int shift;

    inline int index(Bitboard occ) const {
        return int(((occ & mask) * magic) >> shift);
    }
};

extern Bitboard pawn_attacks[2][64];
extern Bitboard knight_attacks[64];
extern Bitboard king_attacks[64];
extern Magic bishop_magics[64];
extern Magic rook_magics[64];

void init_bitboards();

inline Bitboard get_bishop_attacks(int sq, Bitboard occ) {
    const Magic& m = bishop_magics[sq];
    return m.attacks[m.index(occ)];
}

inline Bitboard get_rook_attacks(int sq, Bitboard occ) {
    const Magic& m = rook_magics[sq];
    return m.attacks[m.index(occ)];
}

inline Bitboard get_queen_attacks(int sq, Bitboard occ) {
    return get_bishop_attacks(sq, occ) | get_rook_attacks(sq, occ);
}

inline Bitboard get_attacks(PieceType pt, int sq, Bitboard occ, Color c = WHITE) {
    switch (pt) {
        case PAWN:   return pawn_attacks[c][sq];
        case KNIGHT: return knight_attacks[sq];
        case BISHOP: return get_bishop_attacks(sq, occ);
        case ROOK:   return get_rook_attacks(sq, occ);
        case QUEEN:  return get_queen_attacks(sq, occ);
        case KING:   return king_attacks[sq];
        default:     return 0;
    }
}

} // namespace chess
