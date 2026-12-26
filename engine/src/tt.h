#pragma once

#include "types.h"

#include <cstdint>
#include <vector>

namespace chess {

enum TTFlag : uint8_t {
    TT_NONE  = 0,
    TT_EXACT = 1,
    TT_ALPHA = 2, // upper bound (failed low)
    TT_BETA  = 3  // lower bound (failed high)
};

#pragma pack(push, 1)
struct TTEntry {
    uint64_t key;
    Move move;
    int16_t score;
    int8_t depth;
    uint8_t flag_gen; // bits 0..1 = flag, bits 2..7 = generation
};
#pragma pack(pop)
static_assert(sizeof(TTEntry) == 16, "TTEntry must be 16 bytes");

inline int score_to_tt(int score, int ply) {
    if (score >= MATE_THRESHOLD) return score + ply;
    if (score <= -MATE_THRESHOLD) return score - ply;
    return score;
}

inline int score_from_tt(int score, int ply) {
    if (score >= MATE_THRESHOLD) return score - ply;
    if (score <= -MATE_THRESHOLD) return score + ply;
    return score;
}

class TranspositionTable {
public:
    explicit TranspositionTable(size_t mb = 64);

    void resize(size_t mb);
    void clear();
    void new_search() { generation_ = (generation_ + 1) & 0x3F; }

    bool probe(uint64_t key, TTEntry& out) const;
    void store(uint64_t key, Move move, int score, int depth, TTFlag flag, int ply);
    int hashfull() const;

private:
    std::vector<TTEntry> table_;
    size_t mask_ = 0;
    uint8_t generation_ = 0;
};

} // namespace chess
