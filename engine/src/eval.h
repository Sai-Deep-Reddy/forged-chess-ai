#pragma once

#include "types.h"

namespace chess {

class Position;
class NNUE;

// PeSTO tapered evaluation (from side-to-move perspective, in centipawns)
int evaluate_pesto(const Position& pos);

// Unified evaluation (uses NNUE if loaded & enabled, otherwise PeSTO)
int evaluate(const Position& pos, const NNUE* nnue, bool use_nnue);

} // namespace chess
