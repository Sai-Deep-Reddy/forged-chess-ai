#pragma once

#include "types.h"

namespace chess {

class Position;

struct MoveList {
    Move moves[256];
    int count = 0;

    inline void push(Move m) { moves[count++] = m; }
};

// Generates pseudo-legal moves (castling squares are already checked for attacks/occupancy)
void generate_pseudo_legal(const Position& pos, MoveList& list, bool captures_only = false);

// Generates strictly legal moves
void generate_legal(Position& pos, MoveList& list);

} // namespace chess
