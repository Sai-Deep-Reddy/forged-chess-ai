#pragma once

#include "types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace chess {

class Position;

constexpr int NNUE_INPUT_SIZE = 768;
constexpr int NNUE_HIDDEN_SIZE = 512;
constexpr size_t NNUE_EXPECTED_FILE_SIZE =
    32 + (size_t(NNUE_INPUT_SIZE) * NNUE_HIDDEN_SIZE + NNUE_HIDDEN_SIZE + NNUE_HIDDEN_SIZE * 2) * sizeof(int16_t) + sizeof(int32_t);
static_assert(NNUE_EXPECTED_FILE_SIZE == 789540, "NNU1 expected size mismatch");

#pragma pack(push, 1)
struct NNUEHeader {
    char magic[4];        // "NNU1"
    uint32_t version;     // 1
    uint32_t input_size;  // 768
    uint32_t hidden_size; // 512
    int32_t qa;           // 255
    int32_t qb;           // 64
    int32_t eval_scale;   // 400
    uint32_t reserved;    // 0
};
#pragma pack(pop)
static_assert(sizeof(NNUEHeader) == 32, "NNUEHeader must be 32 bytes");

inline int nnue_feature_index(int color, int piece_type, int sq, int perspective) {
    int rel_color = (perspective == 0) ? color : (color ^ 1);
    int rel_sq    = (perspective == 0) ? sq    : (sq ^ 56);
    return rel_color * 384 + piece_type * 64 + rel_sq;
}

struct alignas(32) Accumulator {
    int16_t values[2][NNUE_HIDDEN_SIZE];
};

struct DirtyPiece {
    int num_sub = 0;
    int num_add = 0;
    struct Entry {
        int color;
        int pt;
        int sq;
    };
    Entry sub[2];
    Entry add[2];

    inline void clear() { num_sub = 0; num_add = 0; }
    inline void add_sub(Color c, PieceType pt, int sq) { sub[num_sub++] = {c, pt, sq}; }
    inline void add_add(Color c, PieceType pt, int sq) { add[num_add++] = {c, pt, sq}; }
};

class NNUE {
public:
    NNUE();

    bool load(const std::string& path, std::string* err_out = nullptr);
    bool is_loaded() const { return loaded_; }
    const std::string& loaded_path() const { return loaded_path_; }

    int32_t qa() const { return header_.qa; }
    int32_t qb() const { return header_.qb; }
    int32_t eval_scale() const { return header_.eval_scale; }

    // Full accumulator recompute from board state
    void refresh(const Position& pos, Accumulator& acc) const;

    // Fused copy + incremental update (src -> dst)
    void apply_delta(const Accumulator& src, Accumulator& dst, const DirtyPiece& dp) const;

    // Exact SPEC.md integer SCReLU evaluation from stm perspective
    int evaluate(const Accumulator& acc, Color stm) const;

    // Convenience: full recompute + evaluate (for verification/debugging)
    int evaluate_full(const Position& pos) const;

private:
    bool loaded_ = false;
    std::string loaded_path_;
    NNUEHeader header_{};

    alignas(32) int16_t ft_weights_[NNUE_INPUT_SIZE * NNUE_HIDDEN_SIZE];
    alignas(32) int16_t ft_bias_[NNUE_HIDDEN_SIZE];
    alignas(32) int16_t out_weights_[NNUE_HIDDEN_SIZE * 2];
    int32_t out_bias_ = 0;
};

} // namespace chess
