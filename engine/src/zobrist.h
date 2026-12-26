#pragma once

#include <cstdint>

namespace chess::zobrist {

extern uint64_t piece_keys[12][64];
extern uint64_t castle_keys[16];
extern uint64_t ep_keys[8];
extern uint64_t side_key;

void init();

} // namespace chess::zobrist
