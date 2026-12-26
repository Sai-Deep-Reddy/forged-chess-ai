#include "tt.h"

#include <algorithm>
#include <cstring>

namespace chess {

TranspositionTable::TranspositionTable(size_t mb) {
    resize(mb);
}

void TranspositionTable::resize(size_t mb) {
    mb = std::clamp<size_t>(mb, 1, 512);
    size_t bytes = mb * 1024ULL * 1024ULL;
    size_t count = bytes / sizeof(TTEntry);
    // Round down to power of two for fast masking
    size_t pow2 = 1;
    while (pow2 * 2 <= count) pow2 *= 2;
    table_.assign(pow2, TTEntry{});
    mask_ = pow2 - 1;
    generation_ = 0;
}

void TranspositionTable::clear() {
    std::memset(table_.data(), 0, table_.size() * sizeof(TTEntry));
    generation_ = 0;
}

bool TranspositionTable::probe(uint64_t key, TTEntry& out) const {
    const TTEntry& e = table_[key & mask_];
    if (e.key == key && (e.flag_gen & 0x3) != TT_NONE) {
        out = e;
        return true;
    }
    return false;
}

void TranspositionTable::store(uint64_t key, Move move, int score, int depth, TTFlag flag, int ply) {
    TTEntry& e = table_[key & mask_];
    uint8_t old_flag = e.flag_gen & 0x3;
    uint8_t old_gen = e.flag_gen >> 2;

    bool replace = (old_flag == TT_NONE) ||
                   (old_gen != generation_) ||
                   (e.key == key && (flag == TT_EXACT || depth >= e.depth - 1)) ||
                   (depth >= e.depth + 1);

    if (replace) {
        // Preserve previous best move if we don't have a new one for the same position
        if (move == MOVE_NONE && e.key == key) {
            move = e.move;
        }
        e.key = key;
        e.move = move;
        e.score = static_cast<int16_t>(score_to_tt(score, ply));
        e.depth = static_cast<int8_t>(std::clamp(depth, -128, 127));
        e.flag_gen = static_cast<uint8_t>((flag & 0x3) | (generation_ << 2));
    }
}

int TranspositionTable::hashfull() const {
    int used = 0;
    size_t sample = std::min<size_t>(1000, table_.size());
    for (size_t i = 0; i < sample; ++i) {
        if ((table_[i].flag_gen & 0x3) != TT_NONE && (table_[i].flag_gen >> 2) == generation_) {
            ++used;
        }
    }
    return used;
}

} // namespace chess
