#include "bitboard.h"
#include "zobrist.h"

#include <cstring>
#include <vector>

namespace chess {

Bitboard pawn_attacks[2][64];
Bitboard knight_attacks[64];
Bitboard king_attacks[64];
Magic bishop_magics[64];
Magic rook_magics[64];

namespace {

Bitboard bishop_table[64 * 512];
Bitboard rook_table[64 * 4096];

uint64_t rng_state = 0x9E3779B97F4A7C15ULL;

uint64_t next_u64() {
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 0x2545F4914F6CDD1DULL;
}

uint64_t random_sparse_u64() {
    return next_u64() & next_u64() & next_u64();
}

Bitboard sliding_attacks_slow(int sq, Bitboard occ, bool diag) {
    Bitboard attacks = 0;
    int r0 = rank_of(sq), f0 = file_of(sq);
    static constexpr int dr_b[4] = {1, 1, -1, -1};
    static constexpr int df_b[4] = {1, -1, 1, -1};
    static constexpr int dr_r[4] = {1, -1, 0, 0};
    static constexpr int df_r[4] = {0, 0, 1, -1};
    const int* dr = diag ? dr_b : dr_r;
    const int* df = diag ? df_b : df_r;

    for (int d = 0; d < 4; ++d) {
        int r = r0 + dr[d];
        int f = f0 + df[d];
        while (r >= 0 && r < 8 && f >= 0 && f < 8) {
            Bitboard b = sq_bb(make_sq(f, r));
            attacks |= b;
            if (occ & b) break;
            r += dr[d];
            f += df[d];
        }
    }
    return attacks;
}

Bitboard make_mask(int sq, bool diag) {
    Bitboard mask = 0;
    int r0 = rank_of(sq), f0 = file_of(sq);
    if (diag) {
        for (int r = r0 + 1, f = f0 + 1; r < 7 && f < 7; ++r, ++f) mask |= sq_bb(make_sq(f, r));
        for (int r = r0 + 1, f = f0 - 1; r < 7 && f > 0; ++r, --f) mask |= sq_bb(make_sq(f, r));
        for (int r = r0 - 1, f = f0 + 1; r > 0 && f < 7; --r, ++f) mask |= sq_bb(make_sq(f, r));
        for (int r = r0 - 1, f = f0 - 1; r > 0 && f > 0; --r, --f) mask |= sq_bb(make_sq(f, r));
    } else {
        for (int r = r0 + 1; r < 7; ++r) mask |= sq_bb(make_sq(f0, r));
        for (int r = r0 - 1; r > 0; --r) mask |= sq_bb(make_sq(f0, r));
        for (int f = f0 + 1; f < 7; ++f) mask |= sq_bb(make_sq(f, r0));
        for (int f = f0 - 1; f > 0; --f) mask |= sq_bb(make_sq(f, r0));
    }
    return mask;
}

void init_magic_for_sq(int sq, bool diag, Magic& m, Bitboard* storage) {
    m.mask = make_mask(sq, diag);
    int bits = popcount(m.mask);
    int size = 1 << bits;
    m.shift = 64 - bits;
    m.attacks = storage;

    std::vector<Bitboard> occs(size);
    std::vector<Bitboard> refs(size);
    std::vector<Bitboard> used(size);
    std::vector<int> epoch(size, 0);

    // Enumerate all subsets using Carry-Rippler trick
    Bitboard b = 0;
    int idx = 0;
    do {
        occs[idx] = b;
        refs[idx] = sliding_attacks_slow(sq, b, diag);
        ++idx;
        b = (b - m.mask) & m.mask;
    } while (b != 0);

    int cur_epoch = 0;
    for (;;) {
        uint64_t candidate = random_sparse_u64();
        if (popcount((m.mask * candidate) & 0xFF00000000000000ULL) < 6) continue;
        ++cur_epoch;
        bool fail = false;
        for (int i = 0; i < size; ++i) {
            int j = int(((occs[i] * candidate) >> m.shift));
            if (epoch[j] != cur_epoch) {
                epoch[j] = cur_epoch;
                used[j] = refs[i];
            } else if (used[j] != refs[i]) {
                fail = true;
                break;
            }
        }
        if (!fail) {
            m.magic = candidate;
            for (int i = 0; i < size; ++i) {
                int j = int(((occs[i] * candidate) >> m.shift));
                m.attacks[j] = refs[i];
            }
            return;
        }
    }
}

} // namespace

void init_bitboards() {
    static bool initialized = false;
    if (initialized) return;
    initialized = true;

    for (int sq = 0; sq < 64; ++sq) {
        Bitboard b = sq_bb(sq);

        // Pawn attacks
        pawn_attacks[WHITE][sq] = ((b & NOT_FILE_A) << 7) | ((b & NOT_FILE_H) << 9);
        pawn_attacks[BLACK][sq] = ((b & NOT_FILE_H) >> 7) | ((b & NOT_FILE_A) >> 9);

        // Knight attacks
        Bitboard n = 0;
        n |= (b & NOT_FILE_A) << 15;
        n |= (b & NOT_FILE_H) << 17;
        n |= (b & NOT_FILE_AB) << 6;
        n |= (b & NOT_FILE_GH) << 10;
        n |= (b & NOT_FILE_H) >> 15;
        n |= (b & NOT_FILE_A) >> 17;
        n |= (b & NOT_FILE_GH) >> 6;
        n |= (b & NOT_FILE_AB) >> 10;
        knight_attacks[sq] = n;

        // King attacks
        Bitboard k = 0;
        k |= (b & NOT_FILE_A) << 7;
        k |= b << 8;
        k |= (b & NOT_FILE_H) << 9;
        k |= (b & NOT_FILE_A) >> 1;
        k |= (b & NOT_FILE_H) << 1;
        k |= (b & NOT_FILE_A) >> 9;
        k |= b >> 8;
        k |= (b & NOT_FILE_H) >> 7;
        king_attacks[sq] = k;

        init_magic_for_sq(sq, true, bishop_magics[sq], bishop_table + sq * 512);
        init_magic_for_sq(sq, false, rook_magics[sq], rook_table + sq * 4096);
    }

    zobrist::init();
}

namespace zobrist {

uint64_t piece_keys[12][64];
uint64_t castle_keys[16];
uint64_t ep_keys[8];
uint64_t side_key;

static uint64_t splitmix64(uint64_t& s) {
    uint64_t z = (s += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

void init() {
    uint64_t s = 0x4F52474544434853ULL; // "FORGEDCH"
    for (int p = 0; p < 12; ++p) {
        for (int sq = 0; sq < 64; ++sq) {
            piece_keys[p][sq] = splitmix64(s);
        }
    }
    for (int c = 0; c < 16; ++c) castle_keys[c] = splitmix64(s);
    for (int f = 0; f < 8; ++f) ep_keys[f] = splitmix64(s);
    side_key = splitmix64(s);
}

} // namespace zobrist

} // namespace chess
