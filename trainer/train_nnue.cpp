// FORGED Chess AI — Multithreaded C++17 Sparse NNUE Trainer (from scratch)
// Architecture: Dual-perspective (768 -> 512) x 2 -> 1 with SCReLU
// Follows d:\Downloads\Try\chess-ai\SPEC.md strictly (PackedPos 36B, NNU1 789,540B).

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <numeric>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(__AVX2__)
#include <immintrin.h>
#endif

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

// ============================================================================
// SPEC.md Constants & Binary Formats
// ============================================================================

constexpr int INPUT_SIZE  = 768;
constexpr int HIDDEN_SIZE = 512;
constexpr int OUT_SIZE    = HIDDEN_SIZE * 2; // 1024
constexpr int QA          = 255;
constexpr int QB          = 64;
constexpr int MAX_PIECES  = 32;

constexpr size_t FT_W_COUNT  = static_cast<size_t>(INPUT_SIZE) * HIDDEN_SIZE; // 393,216
constexpr size_t FT_B_COUNT  = static_cast<size_t>(HIDDEN_SIZE);              // 512
constexpr size_t OUT_W_COUNT = static_cast<size_t>(OUT_SIZE);                 // 1,024
constexpr size_t OUT_B_COUNT = 1;
constexpr size_t PARAM_COUNT = FT_W_COUNT + FT_B_COUNT + OUT_W_COUNT + OUT_B_COUNT; // 394,753

constexpr size_t NNUE_FILE_SIZE = 32 + (FT_W_COUNT + FT_B_COUNT + OUT_W_COUNT) * 2 + 4; // 789,540

// Max |ft_w| and |ft_b| clamp during training/export to prevent int16 accumulator overflow
// (32 pieces * 3.0 + 3.0) * 255 = 25,245 < 32,767.
constexpr float MAX_FT_ABS  = 3.0f;
constexpr float MAX_OUT_ABS = 511.0f;

// Max dataset size to keep fully in RAM (bytes). 600 MB ~= 16.67M PackedPos.
constexpr size_t MAX_IN_RAM_BYTES = 600ULL * 1024ULL * 1024ULL;
// Chunk size when streaming larger-than-RAM datasets (must be a reasonable RAM slice)
constexpr size_t STREAM_CHUNK_POS = 4ULL * 1024ULL * 1024ULL; // ~144 MB per chunk

#pragma pack(push, 1)
struct PackedPos {
    uint8_t squares[32];
    uint8_t stm;    // 0 = White to move, 1 = Black to move
    uint8_t result; // From White's perspective: 0=Black win, 1=Draw, 2=White win
    uint8_t ply;
    uint8_t flags;
};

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

struct CheckpointHeader {
    char magic[4];        // "CKP1"
    uint32_t version;     // 1
    uint32_t input_size;  // 768
    uint32_t hidden_size; // 512
    uint32_t epoch;       // last completed epoch
    uint32_t reserved;    // 0
    uint64_t global_step; // total optimizer steps taken
    double best_val_loss;
    float eval_scale;
    uint32_t loss_type;   // 0=MSE, 1=BCE
    uint64_t seed;
};
#pragma pack(pop)

static_assert(sizeof(PackedPos) == 36, "PackedPos must be exactly 36 bytes");
static_assert(sizeof(NNUEHeader) == 32, "NNUEHeader must be 32 bytes");
static_assert(NNUE_FILE_SIZE == 789540, "NNUE file size must be exactly 789,540 bytes");

inline int get_piece(const PackedPos& p, int sq) {
    return (sq & 1) ? (p.squares[sq >> 1] >> 4) : (p.squares[sq >> 1] & 0x0F);
}

inline void set_piece(PackedPos& p, int sq, int pc) {
    uint8_t byte = p.squares[sq >> 1];
    if (sq & 1) {
        byte = static_cast<uint8_t>((byte & 0x0F) | ((pc & 0x0F) << 4));
    } else {
        byte = static_cast<uint8_t>((byte & 0xF0) | (pc & 0x0F));
    }
    p.squares[sq >> 1] = byte;
}

inline int feature_index(int color, int piece_type, int sq, int perspective) {
    int rel_color = (perspective == 0) ? color : (color ^ 1);
    int rel_sq    = (perspective == 0) ? sq    : (sq ^ 56);
    return rel_color * 384 + piece_type * 64 + rel_sq;
}

// Extracts active feature indices ordered as (us = stm, them = stm ^ 1)
inline int extract_features(const PackedPos& p, int feat_us[MAX_PIECES], int feat_them[MAX_PIECES]) {
    int count = 0;
    const int stm = p.stm & 1;
    for (int byte_idx = 0; byte_idx < 32; ++byte_idx) {
        uint8_t b = p.squares[byte_idx];
        if (b == 0) continue;

        int pc0 = b & 0x0F;
        if (pc0 >= 1 && pc0 <= 12 && count < MAX_PIECES) {
            int sq = byte_idx << 1;
            int color = (pc0 >= 7) ? 1 : 0;
            int pt = (pc0 - 1) % 6;
            feat_us[count]   = feature_index(color, pt, sq, stm);
            feat_them[count] = feature_index(color, pt, sq, stm ^ 1);
            ++count;
        }
        int pc1 = b >> 4;
        if (pc1 >= 1 && pc1 <= 12 && count < MAX_PIECES) {
            int sq = (byte_idx << 1) | 1;
            int color = (pc1 >= 7) ? 1 : 0;
            int pt = (pc1 - 1) % 6;
            feat_us[count]   = feature_index(color, pt, sq, stm);
            feat_them[count] = feature_index(color, pt, sq, stm ^ 1);
            ++count;
        }
    }
    return count;
}

// ============================================================================
// Graceful Stop & Atomic File Replacement
// ============================================================================

std::atomic<bool> g_stop_requested{false};

void signal_handler(int) {
    g_stop_requested.store(true, std::memory_order_relaxed);
}

bool atomic_replace_file(const std::string& tmp_path, const std::string& dst_path) {
#if defined(_WIN32)
    if (MoveFileExA(tmp_path.c_str(), dst_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    DWORD err = GetLastError();
    std::cerr << "[warn] MoveFileExA failed (err=" << err << "), falling back to remove+rename\n";
#endif
    std::error_code ec;
    fs::remove(dst_path, ec);
    ec.clear();
    fs::rename(tmp_path, dst_path, ec);
    if (ec) {
        std::cerr << "[error] Failed to rename " << tmp_path << " -> " << dst_path << ": " << ec.message() << "\n";
        return false;
    }
    return true;
}

void ensure_parent_dir(const std::string& path) {
    fs::path p(path);
    if (p.has_parent_path() && !p.parent_path().empty()) {
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
    }
}

// ============================================================================
// Quantized NNU1 Model (for export & exact integer parity verification)
// ============================================================================

struct QuantizedNNUE {
    NNUEHeader header{};
    std::vector<int16_t> ft_weights; // 768 * 512
    std::vector<int16_t> ft_bias;    // 512
    std::vector<int16_t> out_weights;// 1024
    int32_t out_bias = 0;

    QuantizedNNUE()
        : ft_weights(FT_W_COUNT, 0),
          ft_bias(FT_B_COUNT, 0),
          out_weights(OUT_W_COUNT, 0) {}

    // Exact integer inference math matching SPEC.md verbatim
    int forward_cp(const PackedPos& p, int32_t* max_abs_acc_out = nullptr) const {
        int feat_us[MAX_PIECES];
        int feat_them[MAX_PIECES];
        int n = extract_features(p, feat_us, feat_them);

        int32_t us[HIDDEN_SIZE];
        int32_t them[HIDDEN_SIZE];
        for (int h = 0; h < HIDDEN_SIZE; ++h) {
            us[h]   = ft_bias[h];
            them[h] = ft_bias[h];
        }
        for (int i = 0; i < n; ++i) {
            const int16_t* wu = ft_weights.data() + static_cast<size_t>(feat_us[i]) * HIDDEN_SIZE;
            const int16_t* wt = ft_weights.data() + static_cast<size_t>(feat_them[i]) * HIDDEN_SIZE;
            for (int h = 0; h < HIDDEN_SIZE; ++h) {
                us[h]   += wu[h];
                them[h] += wt[h];
            }
        }

        if (max_abs_acc_out) {
            int32_t m = *max_abs_acc_out;
            for (int h = 0; h < HIDDEN_SIZE; ++h) {
                m = std::max(m, std::max(std::abs(us[h]), std::abs(them[h])));
            }
            *max_abs_acc_out = m;
        }

        const int32_t qa = header.qa;
        const int32_t qb = header.qb;
        const int32_t scale = header.eval_scale;

        int64_t sum = 0;
        for (int i = 0; i < HIDDEN_SIZE; ++i) {
            int32_t u = std::clamp<int32_t>(us[i], 0, qa);
            sum += int64_t(u * u) * out_weights[i];
        }
        for (int i = 0; i < HIDDEN_SIZE; ++i) {
            int32_t t = std::clamp<int32_t>(them[i], 0, qa);
            sum += int64_t(t * t) * out_weights[HIDDEN_SIZE + i];
        }
        int64_t scaled = sum / qa + int64_t(out_bias);
        return static_cast<int>((scaled * scale) / (int64_t(qa) * int64_t(qb)));
    }

    bool load(const std::string& path) {
        std::error_code ec;
        auto fsz = fs::file_size(path, ec);
        if (ec || fsz != NNUE_FILE_SIZE) {
            std::cerr << "[error] NNU1 file size mismatch: got " << fsz
                      << ", expected " << NNUE_FILE_SIZE << "\n";
            return false;
        }
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        f.read(reinterpret_cast<char*>(&header), sizeof(NNUEHeader));
        if (std::memcmp(header.magic, "NNU1", 4) != 0 ||
            header.version != 1 ||
            header.input_size != INPUT_SIZE ||
            header.hidden_size != HIDDEN_SIZE ||
            header.qa != QA ||
            header.qb != QB) {
            std::cerr << "[error] Invalid NNU1 header in " << path << "\n";
            return false;
        }
        f.read(reinterpret_cast<char*>(ft_weights.data()),  ft_weights.size() * sizeof(int16_t));
        f.read(reinterpret_cast<char*>(ft_bias.data()),     ft_bias.size() * sizeof(int16_t));
        f.read(reinterpret_cast<char*>(out_weights.data()), out_weights.size() * sizeof(int16_t));
        f.read(reinterpret_cast<char*>(&out_bias),          sizeof(int32_t));
        return f.good();
    }
};

// ============================================================================
// FP32 Model + AdamW Optimizer State
// ============================================================================

inline float clamp_i16_float(float v, float scale) {
    float q = std::round(v * scale);
    if (q > 32767.0f)  q = 32767.0f;
    if (q < -32767.0f) q = -32767.0f;
    return q;
}

inline int16_t quantize_i16(float v, float scale) {
    return static_cast<int16_t>(clamp_i16_float(v, scale));
}

struct Params {
    // Contiguous layout: [ft_w (393216) | ft_b (512) | out_w (1024) | out_b (1)]
    std::vector<float> data;

    Params() : data(PARAM_COUNT, 0.0f) {}

    float* ft_w()  { return data.data(); }
    float* ft_b()  { return data.data() + FT_W_COUNT; }
    float* out_w() { return data.data() + FT_W_COUNT + FT_B_COUNT; }
    float& out_b() { return data[FT_W_COUNT + FT_B_COUNT + OUT_W_COUNT]; }

    const float* ft_w()  const { return data.data(); }
    const float* ft_b()  const { return data.data() + FT_W_COUNT; }
    const float* out_w() const { return data.data() + FT_W_COUNT + FT_B_COUNT; }
    float        out_b() const { return data[FT_W_COUNT + FT_B_COUNT + OUT_W_COUNT]; }

    void zero() { std::memset(data.data(), 0, data.size() * sizeof(float)); }

    void init_random(uint64_t seed) {
        std::mt19937_64 rng(seed);
        // Sparse-aware initialization: ~28 active pieces per perspective -> std = 1/sqrt(64) = 0.125
        // Gives healthy pre-activations inside SCReLU [0, 1] from step 0 with zero pretrained weights.
        std::normal_distribution<float> dist_ft(0.0f, 0.10f);
        // Output layer: E[screlu(x)^2] small across 1024 inputs -> std ~ 0.025 keeps initial eval calm
        std::normal_distribution<float> dist_out(0.0f, 0.025f);

        float* fw = ft_w();
        for (size_t i = 0; i < FT_W_COUNT; ++i) fw[i] = dist_ft(rng);
        float* fb = ft_b();
        for (size_t i = 0; i < FT_B_COUNT; ++i) fb[i] = 0.0f;
        float* ow = out_w();
        for (size_t i = 0; i < OUT_W_COUNT; ++i) ow[i] = dist_out(rng);
        out_b() = 0.0f;
    }

    float forward_raw(const PackedPos& p, float* acc_us_out = nullptr, float* acc_them_out = nullptr) const {
        int feat_us[MAX_PIECES];
        int feat_them[MAX_PIECES];
        int n = extract_features(p, feat_us, feat_them);

        alignas(32) float us[HIDDEN_SIZE];
        alignas(32) float them[HIDDEN_SIZE];

        const float* fb = ft_b();
        const float* fw = ft_w();
        const float* ow = out_w();

        std::memcpy(us, fb, sizeof(us));
        std::memcpy(them, fb, sizeof(them));

#if defined(__AVX2__)
        for (int i = 0; i < n; ++i) {
            const float* wu = fw + static_cast<size_t>(feat_us[i]) * HIDDEN_SIZE;
            const float* wt = fw + static_cast<size_t>(feat_them[i]) * HIDDEN_SIZE;
            for (int h = 0; h < HIDDEN_SIZE; h += 8) {
                __m256 vu = _mm256_loadu_ps(us + h);
                __m256 vt = _mm256_loadu_ps(them + h);
                vu = _mm256_add_ps(vu, _mm256_loadu_ps(wu + h));
                vt = _mm256_add_ps(vt, _mm256_loadu_ps(wt + h));
                _mm256_storeu_ps(us + h, vu);
                _mm256_storeu_ps(them + h, vt);
            }
        }
        const __m256 vzero = _mm256_setzero_ps();
        const __m256 vone  = _mm256_set1_ps(1.0f);
        __m256 vsum = _mm256_setzero_ps();
        for (int h = 0; h < HIDDEN_SIZE; h += 8) {
            __m256 vu = _mm256_min_ps(_mm256_max_ps(_mm256_loadu_ps(us + h), vzero), vone);
            __m256 vt = _mm256_min_ps(_mm256_max_ps(_mm256_loadu_ps(them + h), vzero), vone);
            __m256 su = _mm256_mul_ps(vu, vu);
            __m256 st = _mm256_mul_ps(vt, vt);
            vsum = _mm256_fmadd_ps(su, _mm256_loadu_ps(ow + h), vsum);
            vsum = _mm256_fmadd_ps(st, _mm256_loadu_ps(ow + HIDDEN_SIZE + h), vsum);
        }
        alignas(32) float lanes[8];
        _mm256_store_ps(lanes, vsum);
        float raw = out_b() + (lanes[0] + lanes[1] + lanes[2] + lanes[3] +
                               lanes[4] + lanes[5] + lanes[6] + lanes[7]);
#else
        for (int i = 0; i < n; ++i) {
            const float* wu = fw + static_cast<size_t>(feat_us[i]) * HIDDEN_SIZE;
            const float* wt = fw + static_cast<size_t>(feat_them[i]) * HIDDEN_SIZE;
            for (int h = 0; h < HIDDEN_SIZE; ++h) {
                us[h]   += wu[h];
                them[h] += wt[h];
            }
        }
        float raw = out_b();
        for (int h = 0; h < HIDDEN_SIZE; ++h) {
            float u = std::clamp(us[h], 0.0f, 1.0f);
            float t = std::clamp(them[h], 0.0f, 1.0f);
            raw += (u * u) * ow[h] + (t * t) * ow[HIDDEN_SIZE + h];
        }
#endif

        if (acc_us_out)   std::memcpy(acc_us_out, us, sizeof(us));
        if (acc_them_out) std::memcpy(acc_them_out, them, sizeof(them));
        return raw;
    }

    bool export_nnue(const std::string& path, int32_t eval_scale) const {
        ensure_parent_dir(path);
        const std::string tmp_path = path + ".tmp";

        NNUEHeader hdr{};
        std::memcpy(hdr.magic, "NNU1", 4);
        hdr.version     = 1;
        hdr.input_size  = INPUT_SIZE;
        hdr.hidden_size = HIDDEN_SIZE;
        hdr.qa          = QA;
        hdr.qb          = QB;
        hdr.eval_scale  = eval_scale;
        hdr.reserved    = 0;

        std::vector<int16_t> q_ft_w(FT_W_COUNT);
        std::vector<int16_t> q_ft_b(FT_B_COUNT);
        std::vector<int16_t> q_out_w(OUT_W_COUNT);

        const float* fw = ft_w();
        const float* fb = ft_b();
        const float* ow = out_w();

        for (size_t i = 0; i < FT_W_COUNT; ++i) q_ft_w[i]  = quantize_i16(fw[i], static_cast<float>(QA));
        for (size_t i = 0; i < FT_B_COUNT; ++i) q_ft_b[i]  = quantize_i16(fb[i], static_cast<float>(QA));
        for (size_t i = 0; i < OUT_W_COUNT; ++i) q_out_w[i] = quantize_i16(ow[i], static_cast<float>(QB));
        int32_t q_out_b = static_cast<int32_t>(std::llround(static_cast<double>(out_b()) * QA * QB));

        {
            std::ofstream f(tmp_path, std::ios::binary | std::ios::trunc);
            if (!f) {
                std::cerr << "[error] Could not open temp export file: " << tmp_path << "\n";
                return false;
            }
            f.write(reinterpret_cast<const char*>(&hdr), sizeof(NNUEHeader));
            f.write(reinterpret_cast<const char*>(q_ft_w.data()),  q_ft_w.size() * sizeof(int16_t));
            f.write(reinterpret_cast<const char*>(q_ft_b.data()),  q_ft_b.size() * sizeof(int16_t));
            f.write(reinterpret_cast<const char*>(q_out_w.data()), q_out_w.size() * sizeof(int16_t));
            f.write(reinterpret_cast<const char*>(&q_out_b),       sizeof(int32_t));
            f.flush();
            if (!f.good()) {
                std::cerr << "[error] Write error while exporting " << tmp_path << "\n";
                return false;
            }
        }

        std::error_code ec;
        auto fsz = fs::file_size(tmp_path, ec);
        if (ec || fsz != NNUE_FILE_SIZE) {
            std::cerr << "[error] Exported file size mismatch: " << fsz
                      << " != " << NNUE_FILE_SIZE << "\n";
            fs::remove(tmp_path, ec);
            return false;
        }
        return atomic_replace_file(tmp_path, path);
    }
};

// ============================================================================
// Sparse Forward + Backward Accumulator (per position)
// ============================================================================

inline float fast_sigmoid(float x) {
    if (x >= 16.0f) return 1.0f;
    if (x <= -16.0f) return 0.0f;
    return 1.0f / (1.0f + std::exp(-x));
}

// Accumulates exact loss and sparse gradients into thread-local grad buffer `grad`
inline float forward_backward_one(const Params& params, Params& grad,
                                  const PackedPos& p, int loss_type) {
    int feat_us[MAX_PIECES];
    int feat_them[MAX_PIECES];
    int n = extract_features(p, feat_us, feat_them);

    alignas(32) float us[HIDDEN_SIZE];
    alignas(32) float them[HIDDEN_SIZE];
    alignas(32) float su[HIDDEN_SIZE];
    alignas(32) float st[HIDDEN_SIZE];
    alignas(32) float d_us[HIDDEN_SIZE];
    alignas(32) float d_them[HIDDEN_SIZE];

    const float* fw = params.ft_w();
    const float* fb = params.ft_b();
    const float* ow = params.out_w();

    std::memcpy(us, fb, sizeof(us));
    std::memcpy(them, fb, sizeof(them));

#if defined(__AVX2__)
    for (int i = 0; i < n; ++i) {
        const float* wu = fw + static_cast<size_t>(feat_us[i]) * HIDDEN_SIZE;
        const float* wt = fw + static_cast<size_t>(feat_them[i]) * HIDDEN_SIZE;
        for (int h = 0; h < HIDDEN_SIZE; h += 8) {
            _mm256_store_ps(us + h,   _mm256_add_ps(_mm256_load_ps(us + h),   _mm256_loadu_ps(wu + h)));
            _mm256_store_ps(them + h, _mm256_add_ps(_mm256_load_ps(them + h), _mm256_loadu_ps(wt + h)));
        }
    }
    const __m256 vzero = _mm256_setzero_ps();
    const __m256 vone  = _mm256_set1_ps(1.0f);
    __m256 vsum = _mm256_setzero_ps();
    for (int h = 0; h < HIDDEN_SIZE; h += 8) {
        __m256 vu = _mm256_min_ps(_mm256_max_ps(_mm256_load_ps(us + h), vzero), vone);
        __m256 vt = _mm256_min_ps(_mm256_max_ps(_mm256_load_ps(them + h), vzero), vone);
        __m256 vsu = _mm256_mul_ps(vu, vu);
        __m256 vst = _mm256_mul_ps(vt, vt);
        _mm256_store_ps(su + h, vsu);
        _mm256_store_ps(st + h, vst);
        vsum = _mm256_fmadd_ps(vsu, _mm256_loadu_ps(ow + h), vsum);
        vsum = _mm256_fmadd_ps(vst, _mm256_loadu_ps(ow + HIDDEN_SIZE + h), vsum);
    }
    alignas(32) float lanes[8];
    _mm256_store_ps(lanes, vsum);
    float raw = params.out_b() + (lanes[0] + lanes[1] + lanes[2] + lanes[3] +
                                  lanes[4] + lanes[5] + lanes[6] + lanes[7]);
#else
    for (int i = 0; i < n; ++i) {
        const float* wu = fw + static_cast<size_t>(feat_us[i]) * HIDDEN_SIZE;
        const float* wt = fw + static_cast<size_t>(feat_them[i]) * HIDDEN_SIZE;
        for (int h = 0; h < HIDDEN_SIZE; ++h) {
            us[h]   += wu[h];
            them[h] += wt[h];
        }
    }
    float raw = params.out_b();
    for (int h = 0; h < HIDDEN_SIZE; ++h) {
        float u = std::clamp(us[h], 0.0f, 1.0f);
        float t = std::clamp(them[h], 0.0f, 1.0f);
        su[h] = u * u;
        st[h] = t * t;
        raw += su[h] * ow[h] + st[h] * ow[HIDDEN_SIZE + h];
    }
#endif

    // Target from side-to-move perspective
    float y_white = static_cast<float>(p.result) * 0.5f;
    float y = (p.stm == 0) ? y_white : (1.0f - y_white);
    float pred = fast_sigmoid(raw);

    float loss = 0.0f;
    float d_raw = 0.0f;
    if (loss_type == 0) {
        // MSE on sigmoid probability (standard Bullet/NNUE loss)
        float diff = pred - y;
        loss = diff * diff;
        d_raw = 2.0f * diff * pred * (1.0f - pred);
    } else {
        // Binary cross-entropy on sigmoid probability
        constexpr float eps = 1e-7f;
        float pc = std::clamp(pred, eps, 1.0f - eps);
        loss = -(y * std::log(pc) + (1.0f - y) * std::log(1.0f - pc));
        d_raw = pred - y;
    }

    // Backprop output layer + compute d_us, d_them
    float* g_fw = grad.ft_w();
    float* g_fb = grad.ft_b();
    float* g_ow = grad.out_w();
    grad.out_b() += d_raw;

#if defined(__AVX2__)
    const __m256 vdraw = _mm256_set1_ps(d_raw);
    const __m256 vtwo_draw = _mm256_set1_ps(2.0f * d_raw);
    for (int h = 0; h < HIDDEN_SIZE; h += 8) {
        __m256 vsu = _mm256_load_ps(su + h);
        __m256 vst = _mm256_load_ps(st + h);
        __m256 vow_u = _mm256_loadu_ps(ow + h);
        __m256 vow_t = _mm256_loadu_ps(ow + HIDDEN_SIZE + h);

        _mm256_storeu_ps(g_ow + h,               _mm256_fmadd_ps(vdraw, vsu, _mm256_loadu_ps(g_ow + h)));
        _mm256_storeu_ps(g_ow + HIDDEN_SIZE + h, _mm256_fmadd_ps(vdraw, vst, _mm256_loadu_ps(g_ow + HIDDEN_SIZE + h)));

        __m256 vu = _mm256_load_ps(us + h);
        __m256 vt = _mm256_load_ps(them + h);
        __m256 mu = _mm256_and_ps(_mm256_cmp_ps(vu, vzero, _CMP_GT_OQ), _mm256_cmp_ps(vu, vone, _CMP_LT_OQ));
        __m256 mt = _mm256_and_ps(_mm256_cmp_ps(vt, vzero, _CMP_GT_OQ), _mm256_cmp_ps(vt, vone, _CMP_LT_OQ));

        __m256 vdu = _mm256_and_ps(mu, _mm256_mul_ps(_mm256_mul_ps(vtwo_draw, vow_u), vu));
        __m256 vdt = _mm256_and_ps(mt, _mm256_mul_ps(_mm256_mul_ps(vtwo_draw, vow_t), vt));

        _mm256_store_ps(d_us + h, vdu);
        _mm256_store_ps(d_them + h, vdt);
        _mm256_storeu_ps(g_fb + h, _mm256_add_ps(_mm256_loadu_ps(g_fb + h), _mm256_add_ps(vdu, vdt)));
    }
    for (int i = 0; i < n; ++i) {
        float* gu = g_fw + static_cast<size_t>(feat_us[i]) * HIDDEN_SIZE;
        float* gt = g_fw + static_cast<size_t>(feat_them[i]) * HIDDEN_SIZE;
        for (int h = 0; h < HIDDEN_SIZE; h += 8) {
            _mm256_storeu_ps(gu + h, _mm256_add_ps(_mm256_loadu_ps(gu + h), _mm256_load_ps(d_us + h)));
            _mm256_storeu_ps(gt + h, _mm256_add_ps(_mm256_loadu_ps(gt + h), _mm256_load_ps(d_them + h)));
        }
    }
#else
    const float two_draw = 2.0f * d_raw;
    for (int h = 0; h < HIDDEN_SIZE; ++h) {
        g_ow[h]               += d_raw * su[h];
        g_ow[HIDDEN_SIZE + h] += d_raw * st[h];

        float u = us[h];
        float t = them[h];
        float du = (u > 0.0f && u < 1.0f) ? (two_draw * ow[h] * u) : 0.0f;
        float dt = (t > 0.0f && t < 1.0f) ? (two_draw * ow[HIDDEN_SIZE + h] * t) : 0.0f;
        d_us[h]   = du;
        d_them[h] = dt;
        g_fb[h]  += du + dt;
    }
    for (int i = 0; i < n; ++i) {
        float* gu = g_fw + static_cast<size_t>(feat_us[i]) * HIDDEN_SIZE;
        float* gt = g_fw + static_cast<size_t>(feat_them[i]) * HIDDEN_SIZE;
        for (int h = 0; h < HIDDEN_SIZE; ++h) {
            gu[h] += d_us[h];
            gt[h] += d_them[h];
        }
    }
#endif

    return loss;
}

// ============================================================================
// Validation Metrics
// ============================================================================

struct ValMetrics {
    double loss = 0.0;
    double acc_decisive = 0.0;
    double mae = 0.0;
    double mean_abs_cp = 0.0;
    size_t count = 0;
    size_t decisive = 0;
};

ValMetrics evaluate_dataset(const Params& params, const std::vector<PackedPos>& data,
                            int loss_type, float eval_scale, int num_threads) {
    ValMetrics res;
    if (data.empty()) return res;

    const size_t total = data.size();
    const int T = std::max(1, std::min<int>(num_threads, static_cast<int>(std::min<size_t>(total, 16))));

    struct LocalAccum {
        double loss = 0.0;
        double mae = 0.0;
        double abs_cp = 0.0;
        size_t correct = 0;
        size_t decisive = 0;
    };
    std::vector<LocalAccum> locals(T);
    std::vector<std::thread> workers;
    workers.reserve(T);

    for (int t = 0; t < T; ++t) {
        size_t begin = (total * t) / T;
        size_t end   = (total * (t + 1)) / T;
        workers.emplace_back([&, t, begin, end]() {
            LocalAccum loc;
            for (size_t i = begin; i < end; ++i) {
                const PackedPos& p = data[i];
                float raw = params.forward_raw(p);
                float pred = fast_sigmoid(raw);
                float y_white = static_cast<float>(p.result) * 0.5f;
                float y = (p.stm == 0) ? y_white : (1.0f - y_white);
                float diff = pred - y;

                if (loss_type == 0) {
                    loc.loss += static_cast<double>(diff * diff);
                } else {
                    constexpr float eps = 1e-7f;
                    float pc = std::clamp(pred, eps, 1.0f - eps);
                    loc.loss += -static_cast<double>(y * std::log(pc) + (1.0f - y) * std::log(1.0f - pc));
                }
                loc.mae += std::fabs(static_cast<double>(diff));
                loc.abs_cp += std::fabs(static_cast<double>(raw * eval_scale));
                if (p.result != 1) {
                    ++loc.decisive;
                    bool pred_win = (pred >= 0.5f);
                    bool true_win = (y > 0.5f);
                    if (pred_win == true_win) ++loc.correct;
                }
            }
            locals[t] = loc;
        });
    }
    for (auto& w : workers) w.join();

    double total_loss = 0.0, total_mae = 0.0, total_cp = 0.0;
    size_t total_correct = 0, total_dec = 0;
    for (const auto& loc : locals) {
        total_loss += loc.loss;
        total_mae += loc.mae;
        total_cp += loc.abs_cp;
        total_correct += loc.correct;
        total_dec += loc.decisive;
    }

    res.count = total;
    res.decisive = total_dec;
    res.loss = total_loss / static_cast<double>(total);
    res.mae = total_mae / static_cast<double>(total);
    res.mean_abs_cp = total_cp / static_cast<double>(total);
    res.acc_decisive = (total_dec > 0) ? (static_cast<double>(total_correct) / static_cast<double>(total_dec)) : 0.0;
    return res;
}

// ============================================================================
// Persistent Worker Thread Pool for Zero-Overhead Mini-Batch Parallelism
// ============================================================================

struct StepWorkerPool {
    int num_threads;
    std::vector<Params> local_grads;
    std::vector<double> local_losses;

    // Persistent worker pool state
    std::vector<std::thread> workers;
    std::mutex mtx;
    std::condition_variable cv_work;
    std::condition_variable cv_done;
    std::atomic<bool> stop{false};
    uint64_t generation = 0;
    std::atomic<int> active_remaining{0};

    // Per-phase task parameters
    enum Phase { PHASE_NONE = 0, PHASE_FWD_BWD = 1, PHASE_ADAM = 2 };
    Phase phase = PHASE_NONE;

    // Phase 1 inputs
    const Params* cur_params_c = nullptr;
    const PackedPos* cur_dataset = nullptr;
    const uint32_t* cur_indices = nullptr;
    size_t cur_batch_len = 0;
    int cur_loss_type = 0;

    // Phase 2 inputs
    Params* cur_params = nullptr;
    std::vector<float>* cur_m = nullptr;
    std::vector<float>* cur_v = nullptr;
    float cur_lr = 0.0f;
    float cur_wd = 0.0f;
    float cur_inv_batch = 0.0f;
    float cur_inv_bc1 = 0.0f;
    float cur_inv_bc2 = 0.0f;
    float cur_decay = 0.0f;

    explicit StepWorkerPool(int n_threads)
        : num_threads(std::max(1, n_threads)),
          local_grads(std::max(1, n_threads)),
          local_losses(std::max(1, n_threads), 0.0) {
        // Thread 0 runs on the calling thread; spawn workers 1..num_threads-1
        workers.reserve(num_threads - 1);
        for (int t = 1; t < num_threads; ++t) {
            workers.emplace_back([this, t]() { worker_loop(t); });
        }
    }

    ~StepWorkerPool() {
        {
            std::lock_guard<std::mutex> lk(mtx);
            stop.store(true, std::memory_order_relaxed);
            ++generation;
        }
        cv_work.notify_all();
        for (auto& w : workers) {
            if (w.joinable()) w.join();
        }
    }

    void exec_phase(int t) {
        const int T = num_threads;
        if (phase == PHASE_FWD_BWD) {
            size_t begin = (cur_batch_len * t) / T;
            size_t end   = (cur_batch_len * (t + 1)) / T;
            Params& g = local_grads[t];
            g.zero();
            double loss_sum = 0.0;
            for (size_t i = begin; i < end; ++i) {
                const PackedPos& pos = cur_dataset[cur_indices[i]];
                loss_sum += static_cast<double>(forward_backward_one(*cur_params_c, g, pos, cur_loss_type));
            }
            local_losses[t] = loss_sum;
        } else if (phase == PHASE_ADAM) {
            constexpr float beta1 = 0.9f;
            constexpr float beta2 = 0.999f;
            constexpr float eps   = 1e-8f;
            const size_t ft_b_end  = FT_W_COUNT + FT_B_COUNT;
            const size_t out_w_end = FT_W_COUNT + FT_B_COUNT + OUT_W_COUNT;

            size_t begin = (PARAM_COUNT * t) / T;
            size_t end   = (PARAM_COUNT * (t + 1)) / T;
            float* w_ptr = cur_params->data.data();
            float* m_ptr = cur_m->data();
            float* v_ptr = cur_v->data();
            const float inv_batch = cur_inv_batch;
            const float inv_bc1   = cur_inv_bc1;
            const float inv_bc2   = cur_inv_bc2;
            const float decay     = cur_decay;
            const float lr        = cur_lr;
            const float wd        = cur_wd;

            size_t idx = begin;
#if defined(__AVX2__)
            const __m256 vb1 = _mm256_set1_ps(beta1);
            const __m256 v1mb1 = _mm256_set1_ps(1.0f - beta1);
            const __m256 vb2 = _mm256_set1_ps(beta2);
            const __m256 v1mb2 = _mm256_set1_ps(1.0f - beta2);
            const __m256 veps = _mm256_set1_ps(eps);
            const __m256 vinv_batch = _mm256_set1_ps(inv_batch);
            const __m256 vinv_bc1 = _mm256_set1_ps(inv_bc1);
            const __m256 vinv_bc2 = _mm256_set1_ps(inv_bc2);
            const __m256 vlr = _mm256_set1_ps(lr);
            const __m256 vdecay = _mm256_set1_ps(decay);
            const __m256 vft_min = _mm256_set1_ps(-MAX_FT_ABS);
            const __m256 vft_max = _mm256_set1_ps(MAX_FT_ABS);

            // Fast vectorized bulk inside [0, FT_W_COUNT)
            size_t vec_end = std::min(end, FT_W_COUNT);
            if (idx < vec_end) {
                size_t limit = vec_end & ~size_t(7);
                if (idx % 8 != 0) limit = idx; // fall through if unaligned start
                for (; idx + 8 <= limit; idx += 8) {
                    __m256 vg = _mm256_loadu_ps(local_grads[0].data.data() + idx);
                    for (int k = 1; k < T; ++k) {
                        vg = _mm256_add_ps(vg, _mm256_loadu_ps(local_grads[k].data.data() + idx));
                    }
                    vg = _mm256_mul_ps(vg, vinv_batch);

                    __m256 vm = _mm256_fmadd_ps(v1mb1, vg, _mm256_mul_ps(vb1, _mm256_loadu_ps(m_ptr + idx)));
                    __m256 vv = _mm256_fmadd_ps(v1mb2, _mm256_mul_ps(vg, vg), _mm256_mul_ps(vb2, _mm256_loadu_ps(v_ptr + idx)));
                    _mm256_storeu_ps(m_ptr + idx, vm);
                    _mm256_storeu_ps(v_ptr + idx, vv);

                    __m256 vm_hat = _mm256_mul_ps(vm, vinv_bc1);
                    __m256 vv_hat = _mm256_mul_ps(vv, vinv_bc2);
                    __m256 vw = _mm256_loadu_ps(w_ptr + idx);
                    if (wd > 0.0f) vw = _mm256_mul_ps(vw, vdecay);
                    __m256 vdenom = _mm256_add_ps(_mm256_sqrt_ps(vv_hat), veps);
                    vw = _mm256_sub_ps(vw, _mm256_mul_ps(vlr, _mm256_div_ps(vm_hat, vdenom)));
                    vw = _mm256_min_ps(_mm256_max_ps(vw, vft_min), vft_max);
                    _mm256_storeu_ps(w_ptr + idx, vw);
                }
            }
#endif
            for (; idx < end; ++idx) {
                float g_sum = local_grads[0].data[idx];
                for (int k = 1; k < T; ++k) g_sum += local_grads[k].data[idx];
                float g = g_sum * inv_batch;

                float m = beta1 * m_ptr[idx] + (1.0f - beta1) * g;
                float v = beta2 * v_ptr[idx] + (1.0f - beta2) * g * g;
                m_ptr[idx] = m;
                v_ptr[idx] = v;

                float m_hat = m * inv_bc1;
                float v_hat = v * inv_bc2;
                float w = w_ptr[idx];

                // Decoupled weight decay on weights only (never biases!)
                const bool is_weight = (idx < FT_W_COUNT) || (idx >= ft_b_end && idx < out_w_end);
                if (is_weight && wd > 0.0f) w *= decay;
                w -= lr * m_hat / (std::sqrt(v_hat) + eps);

                if (idx < ft_b_end) {
                    w = std::clamp(w, -MAX_FT_ABS, MAX_FT_ABS);
                } else if (idx < out_w_end) {
                    w = std::clamp(w, -MAX_OUT_ABS, MAX_OUT_ABS);
                }
                w_ptr[idx] = w;
            }
        }
    }

    void worker_loop(int t) {
        uint64_t seen_gen = 0;
        while (true) {
            {
                std::unique_lock<std::mutex> lk(mtx);
                cv_work.wait(lk, [&]() { return generation != seen_gen; });
                seen_gen = generation;
                if (stop.load(std::memory_order_relaxed)) return;
            }
            exec_phase(t);
            if (active_remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                std::lock_guard<std::mutex> lk(mtx);
                cv_done.notify_one();
            }
        }
    }

    void dispatch_and_wait(Phase p) {
        phase = p;
        if (num_threads == 1) {
            exec_phase(0);
            return;
        }
        {
            std::lock_guard<std::mutex> lk(mtx);
            active_remaining.store(num_threads - 1, std::memory_order_release);
            ++generation;
        }
        cv_work.notify_all();
        exec_phase(0); // Calling thread executes slice 0
        if (active_remaining.load(std::memory_order_acquire) != 0) {
            std::unique_lock<std::mutex> lk(mtx);
            cv_done.wait(lk, [&]() { return active_remaining.load(std::memory_order_acquire) == 0; });
        }
    }

    // Runs one deterministic mini-batch forward+backward, merges gradients in fixed
    // thread order, and applies AdamW update in parallel slices.
    double run_batch(Params& params, std::vector<float>& adam_m, std::vector<float>& adam_v,
                     const PackedPos* dataset, const uint32_t* batch_indices, size_t batch_len,
                     int loss_type, float lr, float wd, uint64_t step) {
        if (batch_len == 0) return 0.0;

        cur_params_c  = &params;
        cur_dataset   = dataset;
        cur_indices   = batch_indices;
        cur_batch_len = batch_len;
        cur_loss_type = loss_type;
        dispatch_and_wait(PHASE_FWD_BWD);

        double total_loss = 0.0;
        for (int t = 0; t < num_threads; ++t) total_loss += local_losses[t];

        constexpr float beta1 = 0.9f;
        constexpr float beta2 = 0.999f;
        cur_params    = &params;
        cur_m         = &adam_m;
        cur_v         = &adam_v;
        cur_lr        = lr;
        cur_wd        = wd;
        cur_inv_batch = 1.0f / static_cast<float>(batch_len);
        cur_inv_bc1   = 1.0f / (1.0f - static_cast<float>(std::pow(static_cast<double>(beta1), static_cast<double>(step))));
        cur_inv_bc2   = 1.0f / (1.0f - static_cast<float>(std::pow(static_cast<double>(beta2), static_cast<double>(step))));
        cur_decay     = 1.0f - lr * wd;
        dispatch_and_wait(PHASE_ADAM);

        return total_loss;
    }
};

// ============================================================================
// Checkpoint Save / Load (FP32 + Adam state, atomic write)
// ============================================================================

bool save_checkpoint(const std::string& path, uint32_t epoch, uint64_t global_step,
                     double best_val_loss, float eval_scale, uint32_t loss_type, uint64_t seed,
                     const Params& params, const std::vector<float>& adam_m,
                     const std::vector<float>& adam_v) {
    ensure_parent_dir(path);
    const std::string tmp_path = path + ".tmp";

    CheckpointHeader hdr{};
    std::memcpy(hdr.magic, "CKP1", 4);
    hdr.version       = 1;
    hdr.input_size    = INPUT_SIZE;
    hdr.hidden_size   = HIDDEN_SIZE;
    hdr.epoch         = epoch;
    hdr.reserved      = 0;
    hdr.global_step   = global_step;
    hdr.best_val_loss = best_val_loss;
    hdr.eval_scale    = eval_scale;
    hdr.loss_type     = loss_type;
    hdr.seed          = seed;

    {
        std::ofstream f(tmp_path, std::ios::binary | std::ios::trunc);
        if (!f) {
            std::cerr << "[error] Failed to open checkpoint temp: " << tmp_path << "\n";
            return false;
        }
        f.write(reinterpret_cast<const char*>(&hdr), sizeof(CheckpointHeader));
        f.write(reinterpret_cast<const char*>(params.data.data()), PARAM_COUNT * sizeof(float));
        f.write(reinterpret_cast<const char*>(adam_m.data()), PARAM_COUNT * sizeof(float));
        f.write(reinterpret_cast<const char*>(adam_v.data()), PARAM_COUNT * sizeof(float));
        f.flush();
        if (!f.good()) {
            std::cerr << "[error] Failed writing checkpoint temp: " << tmp_path << "\n";
            return false;
        }
    }
    return atomic_replace_file(tmp_path, path);
}

bool load_checkpoint(const std::string& path, CheckpointHeader& hdr_out,
                     Params& params, std::vector<float>& adam_m, std::vector<float>& adam_v) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.read(reinterpret_cast<char*>(&hdr_out), sizeof(CheckpointHeader));
    if (!f || std::memcmp(hdr_out.magic, "CKP1", 4) != 0 ||
        hdr_out.version != 1 ||
        hdr_out.input_size != INPUT_SIZE ||
        hdr_out.hidden_size != HIDDEN_SIZE) {
        std::cerr << "[error] Invalid checkpoint header: " << path << "\n";
        return false;
    }
    params.data.resize(PARAM_COUNT);
    adam_m.resize(PARAM_COUNT);
    adam_v.resize(PARAM_COUNT);
    f.read(reinterpret_cast<char*>(params.data.data()), PARAM_COUNT * sizeof(float));
    f.read(reinterpret_cast<char*>(adam_m.data()), PARAM_COUNT * sizeof(float));
    f.read(reinterpret_cast<char*>(adam_v.data()), PARAM_COUNT * sizeof(float));
    return f.good();
}

// ============================================================================
// Dataset Utilities
// ============================================================================

uint64_t get_dataset_count(const std::string& path, bool& ok) {
    ok = false;
    std::error_code ec;
    auto fsz = fs::file_size(path, ec);
    if (ec) {
        std::cerr << "[error] Cannot stat dataset file " << path << ": " << ec.message() << "\n";
        return 0;
    }
    if (fsz % sizeof(PackedPos) != 0) {
        std::cerr << "[error] File size " << fsz << " is not a multiple of 36 bytes: " << path << "\n";
        return 0;
    }
    ok = true;
    return fsz / sizeof(PackedPos);
}

bool load_positions(const std::string& path, std::vector<PackedPos>& out, uint64_t max_pos = 0) {
    bool ok = false;
    uint64_t total = get_dataset_count(path, ok);
    if (!ok) return false;
    if (max_pos > 0 && max_pos < total) total = max_pos;
    out.resize(static_cast<size_t>(total));
    if (total == 0) return true;
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        std::cerr << "[error] Cannot open " << path << "\n";
        return false;
    }
    f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(total * sizeof(PackedPos)));
    return f.good();
}

// ============================================================================
// Cosine Learning Rate Schedule with Linear Warmup
// ============================================================================

float compute_lr(uint64_t step, uint64_t total_steps, uint64_t warmup_steps,
                 float base_lr, float min_lr) {
    if (total_steps <= 1) return base_lr;
    if (warmup_steps > 0 && step < warmup_steps) {
        float frac = static_cast<float>(step + 1) / static_cast<float>(warmup_steps);
        return base_lr * frac;
    }
    uint64_t decay_steps = (total_steps > warmup_steps) ? (total_steps - warmup_steps) : 1;
    uint64_t cur = std::min(step - warmup_steps, decay_steps);
    double progress = static_cast<double>(cur) / static_cast<double>(decay_steps);
    constexpr double PI = 3.14159265358979323846;
    double cosine = 0.5 * (1.0 + std::cos(PI * progress));
    return static_cast<float>(min_lr + (base_lr - min_lr) * cosine);
}

// ============================================================================
// Self-Test (--selftest)
// ============================================================================

PackedPos make_synthetic_pos(std::mt19937_64& rng, int idx) {
    PackedPos p{};
    // Always place WK and BK on distinct squares
    int wk_sq = static_cast<int>(rng() % 64);
    int bk_sq = static_cast<int>(rng() % 64);
    while (bk_sq == wk_sq) bk_sq = static_cast<int>(rng() % 64);
    set_piece(p, wk_sq, 6);
    set_piece(p, bk_sq, 12);

    // Add 10..26 random pieces so positions look like real middlegames/endgames
    int extra = 10 + static_cast<int>(rng() % 17);
    int material_diff = 0; // White - Black in rough units
    static const int mat_val[6] = {1, 3, 3, 5, 9, 0};
    for (int i = 0; i < extra; ++i) {
        int sq = static_cast<int>(rng() % 64);
        if (get_piece(p, sq) != 0) continue;
        int color = static_cast<int>(rng() % 2);
        int pt = static_cast<int>(rng() % 5); // P..Q
        if (pt == 0 && (sq < 8 || sq >= 56)) pt = 1; // no pawns on 1st/8th rank
        int pc = (color == 0 ? 1 : 7) + pt;
        set_piece(p, sq, pc);
        material_diff += (color == 0 ? mat_val[pt] : -mat_val[pt]);
    }
    p.stm = static_cast<uint8_t>(idx & 1);
    // Label correlated strongly with material difference so gradient descent clearly learns
    if (material_diff >= 3) p.result = 2;
    else if (material_diff <= -3) p.result = 0;
    else p.result = 1;
    p.ply = static_cast<uint8_t>(12 + (rng() % 80));
    p.flags = 0x10; // is_quiet
    return p;
}

int run_selftest(int threads) {
    std::cout << "=== FORGED NNUE Trainer Self-Test ===\n";
    std::cout << "PackedPos size:  " << sizeof(PackedPos) << " bytes (expected 36)\n";
    std::cout << "NNUEHeader size: " << sizeof(NNUEHeader) << " bytes (expected 32)\n";
    std::cout << "NNU1 file size:  " << NNUE_FILE_SIZE << " bytes (expected 789540)\n";
#if defined(__AVX2__)
    std::cout << "SIMD backend:    AVX2+FMA\n";
#else
    std::cout << "SIMD backend:    Scalar fallback\n";
#endif
    std::cout << "Threads:         " << threads << "\n";

    // 1. Feature index & PackedPos nibble round-trip check
    {
        PackedPos p{};
        set_piece(p, 0, 4);  // a1 White Rook
        set_piece(p, 1, 2);  // b1 White Knight
        set_piece(p, 60, 6); // e8 -> wait e8=60, h8=63
        set_piece(p, 63, 10);
        if (get_piece(p, 0) != 4 || get_piece(p, 1) != 2 || get_piece(p, 60) != 6 || get_piece(p, 63) != 10) {
            std::cerr << "[FAIL] PackedPos nibble encode/decode failed!\n";
            return 1;
        }
        int fw = feature_index(0, 0, 12, 0); // White pawn e2, White view -> 12
        int fb = feature_index(0, 0, 12, 1); // White pawn e2, Black view -> 384 + (12^56=52) = 436
        if (fw != 12 || fb != 436) {
            std::cerr << "[FAIL] Feature index mismatch: fw=" << fw << " fb=" << fb << "\n";
            return 1;
        }
        std::cout << "[PASS] PackedPos nibble & feature_index checks\n";
    }

    // 2. Finite-difference gradient check on random position (verify exact backprop math!)
    {
        std::mt19937_64 rng(42);
        Params params;
        params.init_random(42);
        Params grad;
        grad.zero();
        PackedPos p = make_synthetic_pos(rng, 0);
        float base_loss = forward_backward_one(params, grad, p, 0);

        auto eval_loss_only = [&](const Params& pr) -> float {
            float raw = pr.forward_raw(p);
            float pred = fast_sigmoid(raw);
            float y = (p.stm == 0) ? (p.result * 0.5f) : (1.0f - p.result * 0.5f);
            float d = pred - y;
            return d * d;
        };

        // Check several parameters across ft_w (active feature), ft_b, out_w, out_b
        int feat_us[MAX_PIECES], feat_them[MAX_PIECES];
        int n = extract_features(p, feat_us, feat_them);
        std::vector<size_t> check_idx;
        if (n > 0) {
            check_idx.push_back(static_cast<size_t>(feat_us[0]) * HIDDEN_SIZE + 7);
            check_idx.push_back(static_cast<size_t>(feat_them[0]) * HIDDEN_SIZE + 13);
        }
        check_idx.push_back(FT_W_COUNT + 5);                 // ft_b[5]
        check_idx.push_back(FT_W_COUNT + FT_B_COUNT + 9);    // out_w[9]
        check_idx.push_back(FT_W_COUNT + FT_B_COUNT + 520);  // out_w[520]
        check_idx.push_back(PARAM_COUNT - 1);                // out_b

        const float eps_fd = 1e-3f;
        float max_rel_err = 0.0f;
        for (size_t idx : check_idx) {
            float orig = params.data[idx];
            params.data[idx] = orig + eps_fd;
            float lp = eval_loss_only(params);
            params.data[idx] = orig - eps_fd;
            float lm = eval_loss_only(params);
            params.data[idx] = orig;
            float num_g = (lp - lm) / (2.0f * eps_fd);
            float ana_g = grad.data[idx];
            float denom = std::max(1e-5f, std::max(std::fabs(num_g), std::fabs(ana_g)));
            float rel = std::fabs(num_g - ana_g) / denom;
            if (std::fabs(num_g - ana_g) > 1e-4f) {
                max_rel_err = std::max(max_rel_err, rel);
            }
        }
        if (std::isnan(base_loss) || max_rel_err > 0.05f) {
            std::cerr << "[FAIL] Gradient finite-difference check failed! max_rel_err=" << max_rel_err << "\n";
            return 1;
        }
        std::cout << "[PASS] Finite-difference gradient check (max_rel_err=" << std::fixed
                  << std::setprecision(5) << max_rel_err << ")\n";
    }

    // 3. Synthetic training run + loss drop check + throughput measurement
    const size_t N_SYNTH = 8192;
    const size_t BATCH = 1024;
    const int STEPS = 20;
    std::mt19937_64 rng(20261226);
    std::vector<PackedPos> synth(N_SYNTH);
    for (size_t i = 0; i < N_SYNTH; ++i) synth[i] = make_synthetic_pos(rng, static_cast<int>(i));

    Params params;
    params.init_random(20261226);
    std::vector<float> adam_m(PARAM_COUNT, 0.0f);
    std::vector<float> adam_v(PARAM_COUNT, 0.0f);
    StepWorkerPool pool(threads);

    std::vector<uint32_t> idx(N_SYNTH);
    std::iota(idx.begin(), idx.end(), 0);

    double initial_loss = evaluate_dataset(params, synth, 0, 400.0f, threads).loss;
    auto t0 = std::chrono::steady_clock::now();
    size_t processed = 0;
    for (int s = 0; s < STEPS; ++s) {
        size_t offset = (static_cast<size_t>(s) * BATCH) % N_SYNTH;
        pool.run_batch(params, adam_m, adam_v, synth.data(), idx.data() + offset, BATCH,
                       0, 0.0015f, 1e-4f, static_cast<uint64_t>(s + 1));
        processed += BATCH;
    }
    auto t1 = std::chrono::steady_clock::now();
    double elapsed_sec = std::chrono::duration<double>(t1 - t0).count();
    double final_loss = evaluate_dataset(params, synth, 0, 400.0f, threads).loss;
    double pos_per_sec = (elapsed_sec > 0.0) ? (static_cast<double>(processed) / elapsed_sec) : 0.0;

    std::cout << "[INFO] Synthetic training (" << STEPS << " steps x " << BATCH << "): loss "
              << std::fixed << std::setprecision(5) << initial_loss << " -> " << final_loss
              << " | throughput: " << std::setprecision(0) << pos_per_sec << " pos/sec ("
              << std::setprecision(3) << elapsed_sec << "s)\n";
    if (!(final_loss < initial_loss * 0.90)) {
        std::cerr << "[FAIL] Expected loss to drop cleanly during synthetic training!\n";
        return 1;
    }
    std::cout << "[PASS] Loss dropped cleanly (" << std::setprecision(1)
              << (100.0 * (1.0 - final_loss / initial_loss)) << "% reduction)\n";

    // 4. Quantized NNU1 export -> reload -> exact file size & float-vs-int parity
    const std::string tmp_nnue = "models/_selftest_nnue.bin";
    const std::string tmp_ckpt = "models/_selftest_ckpt.bin";
    if (!params.export_nnue(tmp_nnue, 400)) {
        std::cerr << "[FAIL] Failed to export NNU1!\n";
        return 1;
    }
    std::error_code ec;
    auto fsz = fs::file_size(tmp_nnue, ec);
    if (ec || fsz != NNUE_FILE_SIZE) {
        std::cerr << "[FAIL] Exported NNU1 size " << fsz << " != " << NNUE_FILE_SIZE << "\n";
        return 1;
    }
    QuantizedNNUE qmodel;
    if (!qmodel.load(tmp_nnue)) {
        std::cerr << "[FAIL] Failed to reload exported NNU1!\n";
        return 1;
    }

    // Build ft-only and out-only quantized float clones for error diagnostics
    Params q_ft_only = params;
    Params q_out_only = params;
    for (size_t i = 0; i < FT_W_COUNT; ++i) q_ft_only.ft_w()[i] = qmodel.ft_weights[i] / static_cast<float>(QA);
    for (size_t i = 0; i < FT_B_COUNT; ++i) q_ft_only.ft_b()[i] = qmodel.ft_bias[i] / static_cast<float>(QA);
    for (size_t i = 0; i < OUT_W_COUNT; ++i) q_out_only.out_w()[i] = qmodel.out_weights[i] / static_cast<float>(QB);
    q_out_only.out_b() = qmodel.out_bias / static_cast<float>(QA * QB);

    // Build full quantized float clone (ft + out) to prove exact SPEC.md integer math parity (< 1 cp!)
    Params q_both = params;
    for (size_t i = 0; i < FT_W_COUNT; ++i) q_both.ft_w()[i] = qmodel.ft_weights[i] / static_cast<float>(QA);
    for (size_t i = 0; i < FT_B_COUNT; ++i) q_both.ft_b()[i] = qmodel.ft_bias[i] / static_cast<float>(QA);
    for (size_t i = 0; i < OUT_W_COUNT; ++i) q_both.out_w()[i] = qmodel.out_weights[i] / static_cast<float>(QB);
    q_both.out_b() = qmodel.out_bias / static_cast<float>(QA * QB);

    double sum_abs_err = 0.0, sum_signed_err = 0.0, max_abs_err = 0.0;
    double sum_ft_err = 0.0, sum_out_err = 0.0, sum_abs_cp = 0.0;
    double max_int_math_err = 0.0;
    int32_t max_abs_acc = 0;
    const size_t N_CHECK = 512;
    for (size_t i = 0; i < N_CHECK; ++i) {
        float cp_float = params.forward_raw(synth[i]) * 400.0f;
        float cp_ft    = q_ft_only.forward_raw(synth[i]) * 400.0f;
        float cp_out   = q_out_only.forward_raw(synth[i]) * 400.0f;
        float cp_qboth = q_both.forward_raw(synth[i]) * 400.0f;
        int cp_int     = qmodel.forward_cp(synth[i], &max_abs_acc);
        double diff = static_cast<double>(cp_int) - static_cast<double>(cp_float);
        double math_diff = std::fabs(static_cast<double>(cp_int) - static_cast<double>(cp_qboth));
        sum_signed_err += diff;
        sum_abs_err    += std::fabs(diff);
        sum_ft_err     += std::fabs(static_cast<double>(cp_ft - cp_float));
        sum_out_err    += std::fabs(static_cast<double>(cp_out - cp_float));
        sum_abs_cp     += std::fabs(static_cast<double>(cp_float));
        max_abs_err     = std::max(max_abs_err, std::fabs(diff));
        max_int_math_err = std::max(max_int_math_err, math_diff);
    }
    double avg_err    = sum_abs_err / static_cast<double>(N_CHECK);
    double mean_cp    = sum_abs_cp / static_cast<double>(N_CHECK);
    double bias_err   = sum_signed_err / static_cast<double>(N_CHECK);
    double avg_ft_err = sum_ft_err / static_cast<double>(N_CHECK);
    double avg_out_err= sum_out_err / static_cast<double>(N_CHECK);
    double rel_pct    = (mean_cp > 0.0) ? (100.0 * avg_err / mean_cp) : 0.0;
    std::cout << "[INFO] Integer math parity (q_float vs int64 SCReLU): max_diff="
              << std::fixed << std::setprecision(3) << max_int_math_err << " cp\n";
    std::cout << "[INFO] Quantization parity (" << N_CHECK << " pos): avg_err="
              << std::fixed << std::setprecision(2) << avg_err << " cp ("
              << rel_pct << "% of mean |cp|=" << std::setprecision(0) << mean_cp
              << "), bias=" << std::setprecision(2) << bias_err
              << " cp, ft_err=" << avg_ft_err << " cp, out_err=" << avg_out_err
              << " cp, max_err=" << max_abs_err << " cp, max_|acc|="
              << max_abs_acc << " / 32767\n";
    if (max_int_math_err > 1.01 || avg_ft_err >= 3.0 || avg_err >= 18.0 || max_abs_acc >= 32767) {
        std::cerr << "[FAIL] Quantization error too high or accumulator overflow!\n";
        fs::remove(tmp_nnue, ec);
        return 1;
    }
    std::cout << "[PASS] NNU1 export/reload exact 789,540 bytes & exact SPEC.md integer parity\n";

    // 5. Checkpoint round-trip check
    if (!save_checkpoint(tmp_ckpt, 3, 20, final_loss, 400.0f, 0, 20261226, params, adam_m, adam_v)) {
        std::cerr << "[FAIL] Checkpoint save failed!\n";
        fs::remove(tmp_nnue, ec);
        return 1;
    }
    CheckpointHeader ch{};
    Params rp;
    std::vector<float> rm, rv;
    if (!load_checkpoint(tmp_ckpt, ch, rp, rm, rv) || ch.epoch != 3 || ch.global_step != 20 ||
        rp.data[0] != params.data[0] || rm[10] != adam_m[10] || rv[20] != adam_v[20]) {
        std::cerr << "[FAIL] Checkpoint round-trip mismatch!\n";
        fs::remove(tmp_nnue, ec);
        fs::remove(tmp_ckpt, ec);
        return 1;
    }
    std::cout << "[PASS] Checkpoint save/load round-trip verified\n";

    // Clean up selftest temp files
    fs::remove(tmp_nnue, ec);
    fs::remove(tmp_ckpt, ec);

    // 6. Throughput micro-benchmark at realistic batch size 16384
    const size_t BENCH_BATCH = 16384;
    std::vector<PackedPos> bench_data(BENCH_BATCH);
    for (size_t i = 0; i < BENCH_BATCH; ++i) bench_data[i] = make_synthetic_pos(rng, static_cast<int>(i));
    std::vector<uint32_t> bidx(BENCH_BATCH);
    std::iota(bidx.begin(), bidx.end(), 0);
    // Warmup 1 batch
    pool.run_batch(params, adam_m, adam_v, bench_data.data(), bidx.data(), BENCH_BATCH,
                   0, 0.001f, 1e-4f, 100);
    auto bt0 = std::chrono::steady_clock::now();
    const int BENCH_ITERS = 4;
    for (int i = 0; i < BENCH_ITERS; ++i) {
        pool.run_batch(params, adam_m, adam_v, bench_data.data(), bidx.data(), BENCH_BATCH,
                       0, 0.001f, 1e-4f, static_cast<uint64_t>(101 + i));
    }
    auto bt1 = std::chrono::steady_clock::now();
    double bt_sec = std::chrono::duration<double>(bt1 - bt0).count();
    double bench_pps = static_cast<double>(BENCH_BATCH * BENCH_ITERS) / bt_sec;
    std::cout << "[BENCH] Batch=16384, Threads=" << threads << ": "
              << std::fixed << std::setprecision(0) << bench_pps << " pos/sec ("
              << std::setprecision(1) << (bt_sec * 1000.0 / BENCH_ITERS) << " ms/batch)\n";

    std::cout << "=== ALL SELFTESTS PASSED ===\n";
    return 0;
}

// ============================================================================
// CLI Config & Main Training Loop
// ============================================================================

struct Config {
    std::string data_path       = "data/positions.bin";
    std::string val_path        = "data/val.bin";
    std::string out_path        = "models/nnue.bin";
    std::string checkpoint_path = "models/checkpoint.bin";
    std::string log_path        = "models/train_log.csv";
    int epochs                  = 20;
    float lr                    = 0.001f;
    float min_lr                = -1.0f;  // auto: 0.01 * lr
    int warmup_steps            = -1;     // auto: min(500, total_steps / 20)
    size_t batch_size           = 16384;
    float wd                    = 1e-4f;
    int loss_type               = 0;      // 0=mse, 1=bce
    int threads                 = 0;      // auto: min(10, hardware_concurrency)
    float eval_scale            = 400.0f;
    float wdl_lambda            = 1.0f;
    uint64_t max_pos            = 0;      // 0 = all
    uint64_t seed               = 20261226ULL;
    bool resume                 = false;
    int save_every              = 1;
    bool selftest               = false;
};

void print_usage(const char* exe) {
    std::cout << "Usage: " << exe << " [options]\n"
              << "  --data <path>        Training PackedPos file (default: data/positions.bin)\n"
              << "  --val <path>         Validation PackedPos file (default: data/val.bin)\n"
              << "  --out <path>         Exported NNU1 output (default: models/nnue.bin)\n"
              << "  --checkpoint <path>  FP32+Adam checkpoint (default: models/checkpoint.bin)\n"
              << "  --log <path>         CSV metrics log (default: models/train_log.csv)\n"
              << "  --epochs <N>         Total target epochs (default: 20)\n"
              << "  --lr <F>             Peak learning rate (default: 0.001)\n"
              << "  --min-lr <F>         Minimum cosine LR (default: 0.01 * lr)\n"
              << "  --warmup <N>         Warmup optimizer steps (default: auto)\n"
              << "  --batch <N>          Mini-batch size (default: 16384)\n"
              << "  --wd <F>             AdamW weight decay (default: 1e-4)\n"
              << "  --loss <mse|bce>     Loss function on sigmoid (default: mse)\n"
              << "  --threads <N>        Worker threads (default: min(10, cores))\n"
              << "  --eval-scale <F>     Centipawn eval scale (default: 400.0)\n"
              << "  --wdl-lambda <F>     WDL blend weight (default: 1.0 pure game outcome)\n"
              << "  --max-pos <N>        Limit training positions (default: 0 = all)\n"
              << "  --seed <N>           RNG seed (default: 20261226)\n"
              << "  --resume             Resume from checkpoint file if present\n"
              << "  --save-every <N>     Checkpoint interval in epochs (default: 1)\n"
              << "  --selftest           Run self-test, parity & throughput benchmark\n";
}

int main(int argc, char** argv) {
    Config cfg;
    int hw = static_cast<int>(std::thread::hardware_concurrency());
    if (hw <= 0) hw = 4;
    cfg.threads = std::min(10, hw);

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto need_val = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::cerr << "[error] Missing value for " << name << "\n";
                std::exit(1);
            }
            return argv[++i];
        };

        if (arg == "--data") cfg.data_path = need_val("--data");
        else if (arg == "--val") cfg.val_path = need_val("--val");
        else if (arg == "--out") cfg.out_path = need_val("--out");
        else if (arg == "--checkpoint") cfg.checkpoint_path = need_val("--checkpoint");
        else if (arg == "--log") cfg.log_path = need_val("--log");
        else if (arg == "--epochs") cfg.epochs = std::stoi(need_val("--epochs"));
        else if (arg == "--lr") cfg.lr = std::stof(need_val("--lr"));
        else if (arg == "--min-lr") cfg.min_lr = std::stof(need_val("--min-lr"));
        else if (arg == "--warmup") cfg.warmup_steps = std::stoi(need_val("--warmup"));
        else if (arg == "--batch") cfg.batch_size = static_cast<size_t>(std::stoull(need_val("--batch")));
        else if (arg == "--wd") cfg.wd = std::stof(need_val("--wd"));
        else if (arg == "--loss") {
            std::string l = need_val("--loss");
            if (l == "mse") cfg.loss_type = 0;
            else if (l == "bce") cfg.loss_type = 1;
            else {
                std::cerr << "[error] Unknown --loss value: " << l << " (use mse or bce)\n";
                return 1;
            }
        }
        else if (arg == "--threads") cfg.threads = std::max(1, std::stoi(need_val("--threads")));
        else if (arg == "--eval-scale") cfg.eval_scale = std::stof(need_val("--eval-scale"));
        else if (arg == "--wdl-lambda") cfg.wdl_lambda = std::stof(need_val("--wdl-lambda"));
        else if (arg == "--max-pos") cfg.max_pos = std::stoull(need_val("--max-pos"));
        else if (arg == "--seed") cfg.seed = std::stoull(need_val("--seed"));
        else if (arg == "--resume") cfg.resume = true;
        else if (arg == "--save-every") cfg.save_every = std::max(1, std::stoi(need_val("--save-every")));
        else if (arg == "--selftest") cfg.selftest = true;
        else if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        } else {
            std::cerr << "[error] Unknown option: " << arg << "\n";
            print_usage(argv[0]);
            return 1;
        }
    }

    if (cfg.selftest) {
        return run_selftest(cfg.threads);
    }

    if (cfg.wdl_lambda < 0.9999f) {
        std::cout << "[note] --wdl-lambda=" << cfg.wdl_lambda
                  << " specified, but PackedPos stores no search eval score; using pure WDL outcome (1.0).\n";
    }
    if (cfg.min_lr < 0.0f) cfg.min_lr = cfg.lr * 0.01f;
    if (cfg.batch_size == 0) {
        std::cerr << "[error] --batch must be > 0\n";
        return 1;
    }

    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    // Check dataset files
    bool ok = false;
    uint64_t total_train = get_dataset_count(cfg.data_path, ok);
    if (!ok || total_train == 0) {
        std::cerr << "[error] No training positions available in " << cfg.data_path << "\n";
        return 1;
    }
    if (cfg.max_pos > 0 && cfg.max_pos < total_train) {
        total_train = cfg.max_pos;
    }

    std::vector<PackedPos> val_data;
    if (!cfg.val_path.empty() && fs::exists(cfg.val_path)) {
        if (!load_positions(cfg.val_path, val_data)) {
            std::cerr << "[warn] Could not load validation file " << cfg.val_path << ", continuing without val.\n";
            val_data.clear();
        }
    }

    const uint64_t train_bytes = total_train * sizeof(PackedPos);
    const bool in_ram_mode = (train_bytes <= MAX_IN_RAM_BYTES);

    std::vector<PackedPos> train_data;
    std::vector<uint32_t> indices;
    if (in_ram_mode) {
        std::cout << "Loading " << total_train << " train positions ("
                  << std::fixed << std::setprecision(1) << (train_bytes / (1024.0 * 1024.0))
                  << " MB) into RAM...\n" << std::flush;
        if (!load_positions(cfg.data_path, train_data, total_train)) {
            std::cerr << "[error] Failed reading training dataset.\n";
            return 1;
        }
        indices.resize(static_cast<size_t>(total_train));
        std::iota(indices.begin(), indices.end(), 0);
    } else {
        std::cout << "Dataset (" << total_train << " pos, "
                  << std::fixed << std::setprecision(1) << (train_bytes / (1024.0 * 1024.0))
                  << " MB) exceeds RAM cap; using memory-bounded chunk streaming.\n" << std::flush;
    }

    std::cout << "Validation positions: " << val_data.size() << " ("
              << std::fixed << std::setprecision(1)
              << (val_data.size() * sizeof(PackedPos) / (1024.0 * 1024.0)) << " MB)\n";
    std::cout << "Config: arch=(768->512)x2->1 SCReLU, loss=" << (cfg.loss_type == 0 ? "mse" : "bce")
              << ", epochs=" << cfg.epochs << ", batch=" << cfg.batch_size
              << ", lr=" << std::scientific << std::setprecision(2) << cfg.lr << " -> " << cfg.min_lr
              << ", wd=" << cfg.wd
              << std::fixed << std::setprecision(1) << ", eval_scale=" << cfg.eval_scale
              << ", threads=" << cfg.threads << ", seed=" << cfg.seed << "\n" << std::flush;

    // Initialize or resume model + Adam state
    Params params;
    std::vector<float> adam_m(PARAM_COUNT, 0.0f);
    std::vector<float> adam_v(PARAM_COUNT, 0.0f);
    uint32_t start_epoch = 1;
    uint64_t global_step = 0;
    double best_val_loss = std::numeric_limits<double>::infinity();

    if (cfg.resume && fs::exists(cfg.checkpoint_path)) {
        CheckpointHeader ch{};
        if (!load_checkpoint(cfg.checkpoint_path, ch, params, adam_m, adam_v)) {
            std::cerr << "[error] Failed to resume from " << cfg.checkpoint_path << "\n";
            return 1;
        }
        start_epoch   = ch.epoch + 1;
        global_step   = ch.global_step;
        best_val_loss = ch.best_val_loss;
        std::cout << "Resumed from checkpoint " << cfg.checkpoint_path
                  << " (completed epoch=" << ch.epoch << ", step=" << global_step
                  << ", best_val_loss=" << std::fixed << std::setprecision(6) << best_val_loss << ")\n" << std::flush;
    } else {
        params.init_random(cfg.seed);
        std::cout << "Initialized weights strictly from scratch (seed=" << cfg.seed << ").\n" << std::flush;
    }

    if (start_epoch > static_cast<uint32_t>(cfg.epochs)) {
        std::cout << "Checkpoint already reached epoch " << (start_epoch - 1)
                  << " >= target epochs " << cfg.epochs << ". Nothing to do.\n";
        return 0;
    }

    // Open CSV log (write header if new/empty or not resuming)
    ensure_parent_dir(cfg.log_path);
    const bool log_exists = fs::exists(cfg.log_path) && fs::file_size(cfg.log_path) > 0;
    std::ofstream log_file(cfg.log_path, (cfg.resume && log_exists) ? std::ios::app : std::ios::trunc);
    if (!log_file) {
        std::cerr << "[error] Could not open log file: " << cfg.log_path << "\n";
        return 1;
    }
    if (!(cfg.resume && log_exists)) {
        log_file << "epoch,lr,train_loss,val_loss,val_acc,val_mae,val_mean_abs_cp,epoch_sec,pos_per_sec,best_val_loss,step\n";
        log_file.flush();
    }

    const uint64_t steps_per_epoch = (total_train + cfg.batch_size - 1) / cfg.batch_size;
    const uint64_t total_steps = steps_per_epoch * static_cast<uint64_t>(cfg.epochs);
    const uint64_t warmup_steps = (cfg.warmup_steps >= 0)
        ? static_cast<uint64_t>(cfg.warmup_steps)
        : std::min<uint64_t>(500, total_steps / 20);

    StepWorkerPool pool(cfg.threads);
    const int32_t eval_scale_i = static_cast<int32_t>(std::lround(cfg.eval_scale));

    // Initial validation baseline (only on fresh run)
    if (start_epoch == 1 && !val_data.empty()) {
        ValMetrics init_val = evaluate_dataset(params, val_data, cfg.loss_type, cfg.eval_scale, cfg.threads);
        std::cout << "[init] val_loss=" << std::fixed << std::setprecision(6) << init_val.loss
                  << " val_acc=" << std::setprecision(4) << (init_val.acc_decisive * 100.0) << "%"
                  << " val_mae=" << std::setprecision(4) << init_val.mae
                  << " mean_|cp|=" << std::setprecision(1) << init_val.mean_abs_cp << "\n" << std::flush;
    }

    // Main training loop
    for (uint32_t epoch = start_epoch; epoch <= static_cast<uint32_t>(cfg.epochs); ++epoch) {
        if (g_stop_requested.load(std::memory_order_relaxed)) {
            std::cout << "[info] Stop requested; exiting cleanly before epoch " << epoch << ".\n";
            break;
        }

        auto ep_start = std::chrono::steady_clock::now();
        std::mt19937_64 ep_rng(cfg.seed ^ (0x9E3779B97F4A7C15ULL * static_cast<uint64_t>(epoch)));

        double epoch_loss_sum = 0.0;
        uint64_t epoch_seen = 0;
        float last_lr = cfg.lr;

        if (in_ram_mode) {
            std::shuffle(indices.begin(), indices.end(), ep_rng);
            const size_t N = indices.size();
            size_t batches_done = 0;
            for (size_t off = 0; off < N; off += cfg.batch_size) {
                if (g_stop_requested.load(std::memory_order_relaxed)) break;
                size_t len = std::min(cfg.batch_size, N - off);
                ++global_step;
                last_lr = compute_lr(global_step - 1, total_steps, warmup_steps, cfg.lr, cfg.min_lr);
                double bl = pool.run_batch(params, adam_m, adam_v, train_data.data(),
                                           indices.data() + off, len, cfg.loss_type,
                                           last_lr, cfg.wd, global_step);
                epoch_loss_sum += bl;
                epoch_seen += len;
                ++batches_done;
            }
        } else {
            // Memory-bounded chunk streaming with shuffled chunk order and shuffled intra-chunk order
            const size_t num_chunks = static_cast<size_t>((total_train + STREAM_CHUNK_POS - 1) / STREAM_CHUNK_POS);
            std::vector<size_t> chunk_order(num_chunks);
            std::iota(chunk_order.begin(), chunk_order.end(), 0);
            std::shuffle(chunk_order.begin(), chunk_order.end(), ep_rng);

            std::ifstream df(cfg.data_path, std::ios::binary);
            if (!df) {
                std::cerr << "[error] Failed to open training file for streaming: " << cfg.data_path << "\n";
                return 1;
            }
            std::vector<PackedPos> chunk_buf;
            std::vector<uint32_t> chunk_idx;

            for (size_t ci : chunk_order) {
                if (g_stop_requested.load(std::memory_order_relaxed)) break;
                uint64_t start_pos = static_cast<uint64_t>(ci) * STREAM_CHUNK_POS;
                size_t count = static_cast<size_t>(std::min<uint64_t>(STREAM_CHUNK_POS, total_train - start_pos));
                chunk_buf.resize(count);
                df.seekg(static_cast<std::streamoff>(start_pos * sizeof(PackedPos)), std::ios::beg);
                df.read(reinterpret_cast<char*>(chunk_buf.data()), static_cast<std::streamsize>(count * sizeof(PackedPos)));
                if (!df) {
                    std::cerr << "[error] Stream read error at pos " << start_pos << "\n";
                    return 1;
                }
                chunk_idx.resize(count);
                std::iota(chunk_idx.begin(), chunk_idx.end(), 0);
                std::shuffle(chunk_idx.begin(), chunk_idx.end(), ep_rng);

                for (size_t off = 0; off < count; off += cfg.batch_size) {
                    if (g_stop_requested.load(std::memory_order_relaxed)) break;
                    size_t len = std::min(cfg.batch_size, count - off);
                    ++global_step;
                    last_lr = compute_lr(global_step - 1, total_steps, warmup_steps, cfg.lr, cfg.min_lr);
                    double bl = pool.run_batch(params, adam_m, adam_v, chunk_buf.data(),
                                               chunk_idx.data() + off, len, cfg.loss_type,
                                               last_lr, cfg.wd, global_step);
                    epoch_loss_sum += bl;
                    epoch_seen += len;
                }
            }
        }

        if (epoch_seen == 0) break;
        double train_loss = epoch_loss_sum / static_cast<double>(epoch_seen);
        auto ep_end = std::chrono::steady_clock::now();
        double ep_sec = std::chrono::duration<double>(ep_end - ep_start).count();
        double pps = (ep_sec > 0.0) ? (static_cast<double>(epoch_seen) / ep_sec) : 0.0;

        ValMetrics val{};
        double monitor_loss = train_loss;
        if (!val_data.empty()) {
            val = evaluate_dataset(params, val_data, cfg.loss_type, cfg.eval_scale, cfg.threads);
            monitor_loss = val.loss;
        }

        bool is_best = (monitor_loss < best_val_loss);
        if (is_best) {
            best_val_loss = monitor_loss;
            if (!params.export_nnue(cfg.out_path, eval_scale_i)) {
                std::cerr << "[error] Failed exporting best NNU1 model to " << cfg.out_path << "\n";
            }
        }

        if (is_best || (epoch % static_cast<uint32_t>(cfg.save_every) == 0) ||
            epoch == static_cast<uint32_t>(cfg.epochs) || g_stop_requested.load(std::memory_order_relaxed)) {
            if (!save_checkpoint(cfg.checkpoint_path, epoch, global_step, best_val_loss,
                                 cfg.eval_scale, static_cast<uint32_t>(cfg.loss_type), cfg.seed,
                                 params, adam_m, adam_v)) {
                std::cerr << "[error] Failed saving checkpoint to " << cfg.checkpoint_path << "\n";
            }
        }

        std::cout << "Epoch " << std::setw(3) << epoch << "/" << cfg.epochs
                  << " | lr=" << std::scientific << std::setprecision(2) << last_lr
                  << " | train=" << std::fixed << std::setprecision(6) << train_loss
                  << " | val=" << std::setprecision(6) << val.loss
                  << " | acc=" << std::setprecision(2) << (val.acc_decisive * 100.0) << "%"
                  << " | mae=" << std::setprecision(4) << val.mae
                  << " | |cp|=" << std::setprecision(0) << val.mean_abs_cp
                  << " | " << std::setprecision(1) << ep_sec << "s ("
                  << std::setprecision(0) << pps << " pos/s)"
                  << (is_best ? " [BEST]" : "") << "\n" << std::flush;

        log_file << epoch << ","
                 << std::scientific << std::setprecision(6) << last_lr << ","
                 << std::fixed << std::setprecision(8) << train_loss << ","
                 << std::setprecision(8) << val.loss << ","
                 << std::setprecision(6) << val.acc_decisive << ","
                 << std::setprecision(6) << val.mae << ","
                 << std::setprecision(2) << val.mean_abs_cp << ","
                 << std::setprecision(3) << ep_sec << ","
                 << std::setprecision(1) << pps << ","
                 << std::setprecision(8) << best_val_loss << ","
                 << global_step << "\n";
        log_file.flush();
    }

    std::cout << "Training complete. Best monitored loss: " << std::fixed << std::setprecision(6)
              << best_val_loss << " | Best NNU1: " << cfg.out_path
              << " | Checkpoint: " << cfg.checkpoint_path << "\n" << std::flush;
    return 0;
}
