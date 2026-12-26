#include "nnue.h"
#include "position.h"

#include <algorithm>
#include <cstring>
#include <fstream>

#if defined(__AVX2__)
#include <immintrin.h>
#endif

namespace chess {

NNUE::NNUE() {
    std::memset(&header_, 0, sizeof(header_));
    std::memset(ft_weights_, 0, sizeof(ft_weights_));
    std::memset(ft_bias_, 0, sizeof(ft_bias_));
    std::memset(out_weights_, 0, sizeof(out_weights_));
}

bool NNUE::load(const std::string& path, std::string* err_out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        if (err_out) *err_out = "Cannot open file: " + path;
        return false;
    }

    auto size = static_cast<size_t>(in.tellg());
    if (size != NNUE_EXPECTED_FILE_SIZE) {
        if (err_out) {
            *err_out = "Invalid NNUE file size: got " + std::to_string(size) +
                       ", expected " + std::to_string(NNUE_EXPECTED_FILE_SIZE);
        }
        return false;
    }

    in.seekg(0, std::ios::beg);
    NNUEHeader hdr{};
    if (!in.read(reinterpret_cast<char*>(&hdr), sizeof(hdr))) {
        if (err_out) *err_out = "Failed to read NNUE header";
        return false;
    }

    if (std::memcmp(hdr.magic, "NNU1", 4) != 0) {
        if (err_out) *err_out = "Invalid NNUE magic (expected NNU1)";
        return false;
    }
    if (hdr.version != 1 || hdr.input_size != NNUE_INPUT_SIZE || hdr.hidden_size != NNUE_HIDDEN_SIZE) {
        if (err_out) *err_out = "Unsupported NNUE header version or dimensions";
        return false;
    }
    if (hdr.qa <= 0 || hdr.qb <= 0 || hdr.eval_scale <= 0) {
        if (err_out) *err_out = "Invalid NNUE quantization constants";
        return false;
    }

    if (!in.read(reinterpret_cast<char*>(ft_weights_), sizeof(ft_weights_)) ||
        !in.read(reinterpret_cast<char*>(ft_bias_), sizeof(ft_bias_)) ||
        !in.read(reinterpret_cast<char*>(out_weights_), sizeof(out_weights_)) ||
        !in.read(reinterpret_cast<char*>(&out_bias_), sizeof(out_bias_))) {
        if (err_out) *err_out = "Failed to read NNUE payload";
        return false;
    }

    header_ = hdr;
    loaded_ = true;
    loaded_path_ = path;
    return true;
}

void NNUE::refresh(const Position& pos, Accumulator& acc) const {
    for (int persp = 0; persp < 2; ++persp) {
        int16_t* dst = acc.values[persp];
        std::memcpy(dst, ft_bias_, sizeof(ft_bias_));

        for (int c = 0; c < 2; ++c) {
            for (int pt = 0; pt < 6; ++pt) {
                Bitboard bb = pos.pieces[c][pt];
                while (bb) {
                    int sq = pop_lsb(bb);
                    int idx = nnue_feature_index(c, pt, sq, persp);
                    const int16_t* w = ft_weights_ + idx * NNUE_HIDDEN_SIZE;
#if defined(__AVX2__)
                    for (int i = 0; i < NNUE_HIDDEN_SIZE; i += 16) {
                        __m256i v = _mm256_load_si256(reinterpret_cast<const __m256i*>(dst + i));
                        __m256i wi = _mm256_load_si256(reinterpret_cast<const __m256i*>(w + i));
                        v = _mm256_add_epi16(v, wi);
                        _mm256_store_si256(reinterpret_cast<__m256i*>(dst + i), v);
                    }
#else
                    for (int i = 0; i < NNUE_HIDDEN_SIZE; ++i) {
                        dst[i] = static_cast<int16_t>(dst[i] + w[i]);
                    }
#endif
                }
            }
        }
    }
}

void NNUE::apply_delta(const Accumulator& src, Accumulator& dst, const DirtyPiece& dp) const {
    for (int persp = 0; persp < 2; ++persp) {
        const int16_t* s = src.values[persp];
        int16_t* d = dst.values[persp];

        if (dp.num_sub == 1 && dp.num_add == 1) {
            const int16_t* w_sub = ft_weights_ + nnue_feature_index(dp.sub[0].color, dp.sub[0].pt, dp.sub[0].sq, persp) * NNUE_HIDDEN_SIZE;
            const int16_t* w_add = ft_weights_ + nnue_feature_index(dp.add[0].color, dp.add[0].pt, dp.add[0].sq, persp) * NNUE_HIDDEN_SIZE;
#if defined(__AVX2__)
            for (int i = 0; i < NNUE_HIDDEN_SIZE; i += 16) {
                __m256i v = _mm256_load_si256(reinterpret_cast<const __m256i*>(s + i));
                v = _mm256_sub_epi16(v, _mm256_load_si256(reinterpret_cast<const __m256i*>(w_sub + i)));
                v = _mm256_add_epi16(v, _mm256_load_si256(reinterpret_cast<const __m256i*>(w_add + i)));
                _mm256_store_si256(reinterpret_cast<__m256i*>(d + i), v);
            }
#else
            for (int i = 0; i < NNUE_HIDDEN_SIZE; ++i) {
                d[i] = static_cast<int16_t>(s[i] - w_sub[i] + w_add[i]);
            }
#endif
        } else if (dp.num_sub == 2 && dp.num_add == 1) {
            const int16_t* w_sub0 = ft_weights_ + nnue_feature_index(dp.sub[0].color, dp.sub[0].pt, dp.sub[0].sq, persp) * NNUE_HIDDEN_SIZE;
            const int16_t* w_sub1 = ft_weights_ + nnue_feature_index(dp.sub[1].color, dp.sub[1].pt, dp.sub[1].sq, persp) * NNUE_HIDDEN_SIZE;
            const int16_t* w_add0 = ft_weights_ + nnue_feature_index(dp.add[0].color, dp.add[0].pt, dp.add[0].sq, persp) * NNUE_HIDDEN_SIZE;
#if defined(__AVX2__)
            for (int i = 0; i < NNUE_HIDDEN_SIZE; i += 16) {
                __m256i v = _mm256_load_si256(reinterpret_cast<const __m256i*>(s + i));
                v = _mm256_sub_epi16(v, _mm256_load_si256(reinterpret_cast<const __m256i*>(w_sub0 + i)));
                v = _mm256_sub_epi16(v, _mm256_load_si256(reinterpret_cast<const __m256i*>(w_sub1 + i)));
                v = _mm256_add_epi16(v, _mm256_load_si256(reinterpret_cast<const __m256i*>(w_add0 + i)));
                _mm256_store_si256(reinterpret_cast<__m256i*>(d + i), v);
            }
#else
            for (int i = 0; i < NNUE_HIDDEN_SIZE; ++i) {
                d[i] = static_cast<int16_t>(s[i] - w_sub0[i] - w_sub1[i] + w_add0[i]);
            }
#endif
        } else if (dp.num_sub == 2 && dp.num_add == 2) {
            const int16_t* w_sub0 = ft_weights_ + nnue_feature_index(dp.sub[0].color, dp.sub[0].pt, dp.sub[0].sq, persp) * NNUE_HIDDEN_SIZE;
            const int16_t* w_sub1 = ft_weights_ + nnue_feature_index(dp.sub[1].color, dp.sub[1].pt, dp.sub[1].sq, persp) * NNUE_HIDDEN_SIZE;
            const int16_t* w_add0 = ft_weights_ + nnue_feature_index(dp.add[0].color, dp.add[0].pt, dp.add[0].sq, persp) * NNUE_HIDDEN_SIZE;
            const int16_t* w_add1 = ft_weights_ + nnue_feature_index(dp.add[1].color, dp.add[1].pt, dp.add[1].sq, persp) * NNUE_HIDDEN_SIZE;
#if defined(__AVX2__)
            for (int i = 0; i < NNUE_HIDDEN_SIZE; i += 16) {
                __m256i v = _mm256_load_si256(reinterpret_cast<const __m256i*>(s + i));
                v = _mm256_sub_epi16(v, _mm256_load_si256(reinterpret_cast<const __m256i*>(w_sub0 + i)));
                v = _mm256_sub_epi16(v, _mm256_load_si256(reinterpret_cast<const __m256i*>(w_sub1 + i)));
                v = _mm256_add_epi16(v, _mm256_load_si256(reinterpret_cast<const __m256i*>(w_add0 + i)));
                v = _mm256_add_epi16(v, _mm256_load_si256(reinterpret_cast<const __m256i*>(w_add1 + i)));
                _mm256_store_si256(reinterpret_cast<__m256i*>(d + i), v);
            }
#else
            for (int i = 0; i < NNUE_HIDDEN_SIZE; ++i) {
                d[i] = static_cast<int16_t>(s[i] - w_sub0[i] - w_sub1[i] + w_add0[i] + w_add1[i]);
            }
#endif
        } else {
            std::memcpy(d, s, sizeof(int16_t) * NNUE_HIDDEN_SIZE);
            for (int k = 0; k < dp.num_sub; ++k) {
                const int16_t* w = ft_weights_ + nnue_feature_index(dp.sub[k].color, dp.sub[k].pt, dp.sub[k].sq, persp) * NNUE_HIDDEN_SIZE;
                for (int i = 0; i < NNUE_HIDDEN_SIZE; ++i) d[i] = static_cast<int16_t>(d[i] - w[i]);
            }
            for (int k = 0; k < dp.num_add; ++k) {
                const int16_t* w = ft_weights_ + nnue_feature_index(dp.add[k].color, dp.add[k].pt, dp.add[k].sq, persp) * NNUE_HIDDEN_SIZE;
                for (int i = 0; i < NNUE_HIDDEN_SIZE; ++i) d[i] = static_cast<int16_t>(d[i] + w[i]);
            }
        }
    }
}

int NNUE::evaluate(const Accumulator& acc, Color stm) const {
    const int16_t* us = acc.values[stm];
    const int16_t* them = acc.values[stm ^ 1];
    const int32_t qa = header_.qa;
    const int32_t qb = header_.qb;
    const int32_t eval_scale = header_.eval_scale;

    int64_t sum = 0;

#if defined(__AVX2__)
    if (qa <= 32767) {
        const __m256i vzero = _mm256_setzero_si256();
        const __m256i vqa = _mm256_set1_epi16(static_cast<int16_t>(qa));
        __m256i vsum0 = _mm256_setzero_si256();
        __m256i vsum1 = _mm256_setzero_si256();

        auto accumulate_half = [&](const int16_t* act, const int16_t* w) {
            for (int i = 0; i < NNUE_HIDDEN_SIZE; i += 8) {
                // Load 8 int16 activations and 8 int16 weights
                __m128i a16 = _mm_load_si128(reinterpret_cast<const __m128i*>(act + i));
                __m128i w16 = _mm_load_si128(reinterpret_cast<const __m128i*>(w + i));
                // Clamp to [0, qa]
                a16 = _mm_max_epi16(_mm_min_epi16(a16, _mm256_castsi256_si128(vqa)), _mm256_castsi256_si128(vzero));
                // Widen to 8 x int32
                __m256i a32 = _mm256_cvtepi16_epi32(a16);
                __m256i w32 = _mm256_cvtepi16_epi32(w16);
                // a^2 (fits in int32 since qa <= 32767 -> qa^2 <= 1,073,676,289)
                __m256i sq = _mm256_mullo_epi32(a32, a32);
                // Exact int64 multiply-accumulate for even and odd lanes
                vsum0 = _mm256_add_epi64(vsum0, _mm256_mul_epi32(sq, w32));
                __m256i sq_hi = _mm256_srli_epi64(sq, 32);
                __m256i w_hi  = _mm256_srli_epi64(w32, 32);
                vsum1 = _mm256_add_epi64(vsum1, _mm256_mul_epi32(sq_hi, w_hi));
            }
        };

        accumulate_half(us, out_weights_);
        accumulate_half(them, out_weights_ + NNUE_HIDDEN_SIZE);

        __m256i total = _mm256_add_epi64(vsum0, vsum1);
        alignas(32) int64_t lanes[4];
        _mm256_store_si256(reinterpret_cast<__m256i*>(lanes), total);
        sum = lanes[0] + lanes[1] + lanes[2] + lanes[3];
    } else
#endif
    {
        for (int i = 0; i < NNUE_HIDDEN_SIZE; ++i) {
            int32_t u = std::clamp<int32_t>(us[i], 0, qa);
            sum += int64_t(u) * int64_t(u) * out_weights_[i];
        }
        for (int i = 0; i < NNUE_HIDDEN_SIZE; ++i) {
            int32_t t = std::clamp<int32_t>(them[i], 0, qa);
            sum += int64_t(t) * int64_t(t) * out_weights_[NNUE_HIDDEN_SIZE + i];
        }
    }

    int64_t scaled = sum / qa + int64_t(out_bias_);
    int score_cp = static_cast<int>((scaled * eval_scale) / (int64_t(qa) * int64_t(qb)));
    return score_cp;
}

int NNUE::evaluate_full(const Position& pos) const {
    Accumulator acc{};
    refresh(pos, acc);
    return evaluate(acc, pos.stm);
}

} // namespace chess
