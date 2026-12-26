#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

#pragma pack(push, 1)
struct PackedPos {
    uint8_t squares[32]; // 4 bits per square, sq = rank * 8 + file (a1=0, h1=7, a8=56, h8=63)
                         // even sq -> squares[sq >> 1] & 0x0F
                         // odd  sq -> (squares[sq >> 1] >> 4) & 0x0F
                         // Piece codes:
                         //   0 = empty
                         //   1 = WP, 2 = WN, 3 = WB, 4 = WR, 5 = WQ, 6 = WK
                         //   7 = BP, 8 = BN, 9 = BB, 10 = BR, 11 = BQ, 12 = BK
    uint8_t stm;         // 0 = White to move, 1 = Black to move
    uint8_t result;      // From WHITE's perspective: 0 = Black win, 1 = Draw, 2 = White win
    uint8_t ply;         // Half-move ply (0..255, capped at 255)
    uint8_t flags;       // bit0=WK, bit1=WQ, bit2=BK, bit3=BQ, bit4=is_quiet
};
#pragma pack(pop)
static_assert(sizeof(PackedPos) == 36, "PackedPos must be exactly 36 bytes");

static inline int get_piece(const PackedPos& p, int sq) {
    return (sq & 1) ? (p.squares[sq >> 1] >> 4) : (p.squares[sq >> 1] & 0x0F);
}

static inline void set_piece(PackedPos& p, int sq, int pc) {
    uint8_t& b = p.squares[sq >> 1];
    if (sq & 1) {
        b = static_cast<uint8_t>((b & 0x0F) | ((pc & 0x0F) << 4));
    } else {
        b = static_cast<uint8_t>((b & 0xF0) | (pc & 0x0F));
    }
}

static inline int piece_color(int pc) { return (pc >= 7) ? 1 : 0; }
static inline int piece_type(int pc) { return (pc == 0) ? -1 : ((pc - 1) % 6); } // 0=P..5=K
static inline int make_piece(int color, int pt) { return color * 6 + pt + 1; }

static inline uint64_t splitmix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

struct Board {
    uint8_t sq[64];
    int wk_sq = 4;
    int bk_sq = 60;
    int stm = 0;       // 0=W, 1=B
    int castling = 0;  // bit0=WK, bit1=WQ, bit2=BK, bit3=BQ
    int ep_sq = -1;    // -1 or 0..63
    int ply = 0;
    int piece_count = 0;

    void set_startpos() {
        std::memset(sq, 0, sizeof(sq));
        const uint8_t back_rank[8] = {4, 2, 3, 5, 6, 3, 2, 4};
        for (int f = 0; f < 8; ++f) {
            sq[f] = back_rank[f];
            sq[8 + f] = 1;
            sq[48 + f] = 7;
            sq[56 + f] = static_cast<uint8_t>(back_rank[f] + 6);
        }
        wk_sq = 4;
        bk_sq = 60;
        stm = 0;
        castling = 0x0F;
        ep_sq = -1;
        ply = 0;
        piece_count = 32;
    }

    bool set_fen(const std::string& fen) {
        std::memset(sq, 0, sizeof(sq));
        wk_sq = -1;
        bk_sq = -1;
        piece_count = 0;
        std::istringstream iss(fen);
        std::string placement, side, castle, ep;
        if (!(iss >> placement >> side)) return false;
        iss >> castle >> ep;

        int r = 7, f = 0;
        for (char c : placement) {
            if (c == '/') {
                if (f != 8) return false;
                --r;
                f = 0;
            } else if (c >= '1' && c <= '8') {
                f += (c - '0');
            } else {
                if (r < 0 || r > 7 || f < 0 || f > 7) return false;
                int pc = 0;
                switch (c) {
                    case 'P': pc = 1; break; case 'N': pc = 2; break; case 'B': pc = 3; break;
                    case 'R': pc = 4; break; case 'Q': pc = 5; break; case 'K': pc = 6; break;
                    case 'p': pc = 7; break; case 'n': pc = 8; break; case 'b': pc = 9; break;
                    case 'r': pc = 10; break; case 'q': pc = 11; break; case 'k': pc = 12; break;
                    default: return false;
                }
                int idx = r * 8 + f;
                sq[idx] = static_cast<uint8_t>(pc);
                if (pc == 6) wk_sq = idx;
                if (pc == 12) bk_sq = idx;
                ++piece_count;
                ++f;
            }
        }
        if (r != 0 || f != 8 || wk_sq < 0 || bk_sq < 0) return false;
        if (side == "w") stm = 0;
        else if (side == "b") stm = 1;
        else return false;

        castling = 0;
        for (char c : castle) {
            if (c == 'K') castling |= 1;
            else if (c == 'Q') castling |= 2;
            else if (c == 'k') castling |= 4;
            else if (c == 'q') castling |= 8;
        }
        ep_sq = -1;
        if (ep.size() == 2 && ep[0] >= 'a' && ep[0] <= 'h' && ep[1] >= '1' && ep[1] <= '8') {
            ep_sq = (ep[1] - '1') * 8 + (ep[0] - 'a');
        }
        ply = 0;
        return true;
    }

    bool is_attacked(int target, int by_color) const {
        int tr = target >> 3;
        int tf = target & 7;

        // Pawn attacks
        int p_pc = make_piece(by_color, 0);
        if (by_color == 0) {
            // White pawn attacks upwards, so look down-left/down-right
            if (tr > 0) {
                if (tf > 0 && sq[(tr - 1) * 8 + (tf - 1)] == p_pc) return true;
                if (tf < 7 && sq[(tr - 1) * 8 + (tf + 1)] == p_pc) return true;
            }
        } else {
            if (tr < 7) {
                if (tf > 0 && sq[(tr + 1) * 8 + (tf - 1)] == p_pc) return true;
                if (tf < 7 && sq[(tr + 1) * 8 + (tf + 1)] == p_pc) return true;
            }
        }

        // Knight attacks
        int n_pc = make_piece(by_color, 1);
        static const int ndr[8] = {-2, -2, -1, -1, 1, 1, 2, 2};
        static const int ndf[8] = {-1, 1, -2, 2, -2, 2, -1, 1};
        for (int i = 0; i < 8; ++i) {
            int nr = tr + ndr[i], nf = tf + ndf[i];
            if ((unsigned)nr < 8u && (unsigned)nf < 8u && sq[nr * 8 + nf] == n_pc) return true;
        }

        // King attacks
        int k_pc = make_piece(by_color, 5);
        for (int dr = -1; dr <= 1; ++dr) {
            for (int df = -1; df <= 1; ++df) {
                if (dr == 0 && df == 0) continue;
                int nr = tr + dr, nf = tf + df;
                if ((unsigned)nr < 8u && (unsigned)nf < 8u && sq[nr * 8 + nf] == k_pc) return true;
            }
        }

        // Diagonal sliders (B/Q)
        int b_pc = make_piece(by_color, 2);
        int q_pc = make_piece(by_color, 4);
        static const int bdr[4] = {-1, -1, 1, 1};
        static const int bdf[4] = {-1, 1, -1, 1};
        for (int d = 0; d < 4; ++d) {
            int nr = tr + bdr[d], nf = tf + bdf[d];
            while ((unsigned)nr < 8u && (unsigned)nf < 8u) {
                int pc = sq[nr * 8 + nf];
                if (pc != 0) {
                    if (pc == b_pc || pc == q_pc) return true;
                    break;
                }
                nr += bdr[d];
                nf += bdf[d];
            }
        }

        // Orthogonal sliders (R/Q)
        int r_pc = make_piece(by_color, 3);
        static const int rdr[4] = {-1, 1, 0, 0};
        static const int rdf[4] = {0, 0, -1, 1};
        for (int d = 0; d < 4; ++d) {
            int nr = tr + rdr[d], nf = tf + rdf[d];
            while ((unsigned)nr < 8u && (unsigned)nf < 8u) {
                int pc = sq[nr * 8 + nf];
                if (pc != 0) {
                    if (pc == r_pc || pc == q_pc) return true;
                    break;
                }
                nr += rdr[d];
                nf += rdf[d];
            }
        }

        return false;
    }

    inline bool in_check(int color) const {
        return is_attacked(color == 0 ? wk_sq : bk_sq, color ^ 1);
    }

    bool path_clear(int from, int to) const {
        int fr = from >> 3, ff = from & 7;
        int tr = to >> 3, tf = to & 7;
        int dr = (tr > fr) ? 1 : (tr < fr ? -1 : 0);
        int df = (tf > ff) ? 1 : (tf < ff ? -1 : 0);
        int r = fr + dr, f = ff + df;
        while (r != tr || f != tf) {
            if (sq[r * 8 + f] != 0) return false;
            r += dr;
            f += df;
        }
        return true;
    }

    bool can_piece_reach(int pt, int color, int from, int to, bool is_capture) const {
        int fr = from >> 3, ff = from & 7;
        int tr = to >> 3, tf = to & 7;
        int dr = tr - fr, df = tf - ff;
        int adr = dr < 0 ? -dr : dr;
        int adf = df < 0 ? -df : df;

        switch (pt) {
            case 0: { // Pawn
                int dir = (color == 0) ? 1 : -1;
                if (is_capture) {
                    return dr == dir && adf == 1;
                } else {
                    if (df != 0) return false;
                    if (dr == dir && sq[to] == 0) return true;
                    int start_rank = (color == 0) ? 1 : 6;
                    if (fr == start_rank && dr == 2 * dir &&
                        sq[(fr + dir) * 8 + ff] == 0 && sq[to] == 0) {
                        return true;
                    }
                    return false;
                }
            }
            case 1: // Knight
                return (adr == 1 && adf == 2) || (adr == 2 && adf == 1);
            case 2: // Bishop
                return adr == adf && adr > 0 && path_clear(from, to);
            case 3: // Rook
                return (adr == 0 || adf == 0) && (adr + adf > 0) && path_clear(from, to);
            case 4: // Queen
                return ((adr == adf && adr > 0) || ((adr == 0 || adf == 0) && (adr + adf > 0))) &&
                       path_clear(from, to);
            case 5: // King
                return adr <= 1 && adf <= 1 && (adr + adf > 0);
            default:
                return false;
        }
    }

    // Apply move and verify legality; returns false if illegal.
    bool apply_raw(int from, int to, int promo_pt, bool is_ep, bool is_castle_k, bool is_castle_q,
                   bool& out_was_capture, bool& out_was_promo) {
        Board backup = *this;
        int pc = sq[from];
        int us = stm;
        int them = us ^ 1;
        out_was_capture = false;
        out_was_promo = false;

        if (is_castle_k) {
            int rank = us == 0 ? 0 : 7;
            int king_from = rank * 8 + 4;
            int rook_from = rank * 8 + 7;
            int flag = us == 0 ? 1 : 4;
            if (!(castling & flag)) return false;
            if (sq[king_from] != make_piece(us, 5) || sq[rook_from] != make_piece(us, 3)) return false;
            if (sq[rank * 8 + 5] != 0 || sq[rank * 8 + 6] != 0) return false;
            if (is_attacked(king_from, them) || is_attacked(rank * 8 + 5, them) ||
                is_attacked(rank * 8 + 6, them)) return false;
            sq[king_from] = 0;
            sq[rook_from] = 0;
            sq[rank * 8 + 6] = static_cast<uint8_t>(make_piece(us, 5));
            sq[rank * 8 + 5] = static_cast<uint8_t>(make_piece(us, 3));
            if (us == 0) { wk_sq = rank * 8 + 6; castling &= ~3; }
            else         { bk_sq = rank * 8 + 6; castling &= ~12; }
            ep_sq = -1;
            stm = them;
            ++ply;
            return true;
        }
        if (is_castle_q) {
            int rank = us == 0 ? 0 : 7;
            int king_from = rank * 8 + 4;
            int rook_from = rank * 8 + 0;
            int flag = us == 0 ? 2 : 8;
            if (!(castling & flag)) return false;
            if (sq[king_from] != make_piece(us, 5) || sq[rook_from] != make_piece(us, 3)) return false;
            if (sq[rank * 8 + 1] != 0 || sq[rank * 8 + 2] != 0 || sq[rank * 8 + 3] != 0) return false;
            if (is_attacked(king_from, them) || is_attacked(rank * 8 + 3, them) ||
                is_attacked(rank * 8 + 2, them)) return false;
            sq[king_from] = 0;
            sq[rook_from] = 0;
            sq[rank * 8 + 2] = static_cast<uint8_t>(make_piece(us, 5));
            sq[rank * 8 + 3] = static_cast<uint8_t>(make_piece(us, 3));
            if (us == 0) { wk_sq = rank * 8 + 2; castling &= ~3; }
            else         { bk_sq = rank * 8 + 2; castling &= ~12; }
            ep_sq = -1;
            stm = them;
            ++ply;
            return true;
        }

        int target_pc = sq[to];
        if (target_pc != 0) {
            if (piece_color(target_pc) == us) return false;
            out_was_capture = true;
            --piece_count;
        }

        sq[from] = 0;
        if (is_ep) {
            int cap_sq = (us == 0) ? (to - 8) : (to + 8);
            if (sq[cap_sq] != make_piece(them, 0)) { *this = backup; return false; }
            sq[cap_sq] = 0;
            out_was_capture = true;
            --piece_count;
        }

        if (promo_pt >= 0) {
            sq[to] = static_cast<uint8_t>(make_piece(us, promo_pt));
            out_was_promo = true;
        } else {
            sq[to] = static_cast<uint8_t>(pc);
        }

        int pt = piece_type(pc);
        if (pt == 5) {
            if (us == 0) { wk_sq = to; castling &= ~3; }
            else         { bk_sq = to; castling &= ~12; }
        }
        // Update castling rights for rook move or rook capture
        if (from == 0 || to == 0) castling &= ~2;
        if (from == 7 || to == 7) castling &= ~1;
        if (from == 56 || to == 56) castling &= ~8;
        if (from == 63 || to == 63) castling &= ~4;

        // Check legality
        if (in_check(us)) {
            *this = backup;
            return false;
        }

        // Update ep_sq
        ep_sq = -1;
        if (pt == 0) {
            int fr = from >> 3, tr = to >> 3;
            if ((us == 0 && fr == 1 && tr == 3) || (us == 1 && fr == 6 && tr == 4)) {
                ep_sq = (from + to) >> 1;
            }
        }
        stm = them;
        ++ply;
        return true;
    }

    bool parse_and_make_san(const std::string& raw, bool& out_capture, bool& out_promo) {
        std::string s = raw;
        // Strip annotations like +, #, !, ?, e.p.
        while (!s.empty()) {
            char c = s.back();
            if (c == '+' || c == '#' || c == '!' || c == '?') s.pop_back();
            else break;
        }
        if (s.empty()) return false;

        // Castling
        if (s == "O-O" || s == "0-0") {
            return apply_raw(0, 0, -1, false, true, false, out_capture, out_promo);
        }
        if (s == "O-O-O" || s == "0-0-0") {
            return apply_raw(0, 0, -1, false, false, true, out_capture, out_promo);
        }

        // Parse promotion
        int promo_pt = -1;
        auto eq = s.find('=');
        if (eq != std::string::npos) {
            if (eq + 1 >= s.size()) return false;
            char pc = static_cast<char>(std::toupper(static_cast<unsigned char>(s[eq + 1])));
            switch (pc) {
                case 'N': promo_pt = 1; break;
                case 'B': promo_pt = 2; break;
                case 'R': promo_pt = 3; break;
                case 'Q': promo_pt = 4; break;
                default: return false;
            }
            s.resize(eq);
        } else if (s.size() >= 3) {
            char last = s.back();
            if (last == 'Q' || last == 'R' || last == 'B' || last == 'N') {
                char prev = s[s.size() - 2];
                if (prev == '1' || prev == '8') {
                    switch (last) {
                        case 'N': promo_pt = 1; break;
                        case 'B': promo_pt = 2; break;
                        case 'R': promo_pt = 3; break;
                        case 'Q': promo_pt = 4; break;
                    }
                    s.pop_back();
                }
            }
        }

        // Parse piece type
        int pt = 0;
        size_t pos = 0;
        if (s[0] == 'N') { pt = 1; pos = 1; }
        else if (s[0] == 'B') { pt = 2; pos = 1; }
        else if (s[0] == 'R') { pt = 3; pos = 1; }
        else if (s[0] == 'Q') { pt = 4; pos = 1; }
        else if (s[0] == 'K') { pt = 5; pos = 1; }
        else if (s[0] == 'P') { pt = 0; pos = 1; } // rare explicit pawn prefix

        if (s.size() < pos + 2) return false;
        // Destination square is last 2 chars
        char dst_f_ch = s[s.size() - 2];
        char dst_r_ch = s[s.size() - 1];
        if (dst_f_ch < 'a' || dst_f_ch > 'h' || dst_r_ch < '1' || dst_r_ch > '8') return false;
        int to = (dst_r_ch - '1') * 8 + (dst_f_ch - 'a');

        int disamb_f = -1, disamb_r = -1;
        bool has_x = false;
        for (size_t i = pos; i + 2 < s.size(); ++i) {
            char c = s[i];
            if (c == 'x' || c == ':' || c == '-') {
                if (c == 'x' || c == ':') has_x = true;
            } else if (c >= 'a' && c <= 'h') {
                disamb_f = c - 'a';
            } else if (c >= '1' && c <= '8') {
                disamb_r = c - '1';
            } else {
                return false;
            }
        }

        int us = stm;
        int target_pc = make_piece(us, pt);
        bool is_ep_move = (pt == 0 && to == ep_sq && sq[to] == 0 && (has_x || (disamb_f >= 0 && disamb_f != (to & 7))));
        bool is_cap = has_x || sq[to] != 0 || is_ep_move;

        // Pawn diagonal move without 'x' is still a capture if ep or occupied
        if (pt == 0 && disamb_f >= 0 && disamb_f != (to & 7)) {
            is_cap = true;
            if (to == ep_sq && sq[to] == 0) is_ep_move = true;
        }

        int matched_from = -1;
        int match_count = 0;
        for (int from = 0; from < 64; ++from) {
            if (sq[from] != target_pc) continue;
            if (disamb_f >= 0 && (from & 7) != disamb_f) continue;
            if (disamb_r >= 0 && (from >> 3) != disamb_r) continue;
            if (!can_piece_reach(pt, us, from, to, is_cap)) continue;

            // Check legality on copy
            Board tmp = *this;
            bool wc = false, wp = false;
            if (tmp.apply_raw(from, to, promo_pt, is_ep_move, false, false, wc, wp)) {
                matched_from = from;
                ++match_count;
                if (match_count > 1) break;
            }
        }

        if (match_count != 1) return false;
        return apply_raw(matched_from, to, promo_pt, is_ep_move, false, false, out_capture, out_promo);
    }

    PackedPos pack(uint8_t result, bool is_quiet) const {
        PackedPos p{};
        for (int i = 0; i < 64; ++i) {
            set_piece(p, i, sq[i]);
        }
        p.stm = static_cast<uint8_t>(stm);
        p.result = result;
        p.ply = static_cast<uint8_t>(ply > 255 ? 255 : ply);
        p.flags = static_cast<uint8_t>((castling & 0x0F) | (is_quiet ? 0x10 : 0x00));
        return p;
    }
};

struct Config {
    std::vector<std::string> inputs;
    std::string out_train = "data/positions.bin";
    std::string out_val = "data/val.bin";
    std::string stats_path = "";
    int min_ply = 8;
    int max_ply = 200;
    int min_pieces = 4;
    int max_per_game = 32;
    int min_elo = 0;
    int val_permille = 25; // 2.5% of games
    bool quiet_only = true;
    bool shuffle = true;
    uint64_t max_positions = 0; // 0 = unlimited
    uint64_t seed = 20261226ULL;
    std::string verify_path = "";
    int verify_samples = 8;
};

struct Stats {
    uint64_t total_games = 0;
    uint64_t parsed_games = 0;
    uint64_t skipped_result = 0;
    uint64_t skipped_variant = 0;
    uint64_t skipped_elo = 0;
    uint64_t skipped_fen = 0;
    uint64_t skipped_san = 0;
    uint64_t skipped_short = 0;
    uint64_t skipped_dup = 0;
    uint64_t train_games = 0;
    uint64_t val_games = 0;
    uint64_t train_pos = 0;
    uint64_t val_pos = 0;
    uint64_t train_wdl[3] = {0, 0, 0}; // 0=Bwin, 1=Draw, 2=Wwin
    uint64_t val_wdl[3] = {0, 0, 0};
    uint64_t total_moves = 0;
};

static std::string to_fen(const PackedPos& p) {
    static const char* pcs = ".PNBRQKpnbrqk";
    std::string s;
    for (int r = 7; r >= 0; --r) {
        int empty = 0;
        for (int f = 0; f < 8; ++f) {
            int pc = get_piece(p, r * 8 + f);
            if (pc == 0) {
                ++empty;
            } else {
                if (empty) { s.push_back(static_cast<char>('0' + empty)); empty = 0; }
                s.push_back((pc >= 0 && pc <= 12) ? pcs[pc] : '?');
            }
        }
        if (empty) s.push_back(static_cast<char>('0' + empty));
        if (r > 0) s.push_back('/');
    }
    s += (p.stm == 0) ? " w " : " b ";
    std::string c;
    if (p.flags & 1) c.push_back('K');
    if (p.flags & 2) c.push_back('Q');
    if (p.flags & 4) c.push_back('k');
    if (p.flags & 8) c.push_back('q');
    s += c.empty() ? "-" : c;
    s += " - 0 ";
    s += std::to_string((p.ply / 2) + 1);
    return s;
}

static int verify_file(const std::string& path, int num_samples) {
    std::error_code ec;
    auto sz = fs::file_size(path, ec);
    if (ec) {
        std::cerr << "ERROR: cannot stat " << path << ": " << ec.message() << "\n";
        return 1;
    }
    if (sz == 0 || (sz % sizeof(PackedPos)) != 0) {
        std::cerr << "ERROR: " << path << " size " << sz << " not a positive multiple of 36\n";
        return 1;
    }
    uint64_t count = sz / sizeof(PackedPos);
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::cerr << "ERROR: cannot open " << path << "\n";
        return 1;
    }

    uint64_t bad_kings = 0, bad_piece = 0, bad_pawn_rank = 0, bad_stm = 0, bad_res = 0, quiet_cnt = 0;
    uint64_t wdl[3] = {0, 0, 0};
    uint64_t stm_cnt[2] = {0, 0};
    uint64_t min_ply = 255, max_ply = 0, sum_ply = 0;

    std::vector<PackedPos> buf(1 << 16);
    std::vector<PackedPos> samples;
    uint64_t step = (num_samples > 0 && count > (uint64_t)num_samples) ? (count / num_samples) : 1;
    uint64_t idx = 0;

    while (in) {
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size() * sizeof(PackedPos)));
        std::streamsize got = in.gcount();
        size_t n = static_cast<size_t>(got) / sizeof(PackedPos);
        for (size_t i = 0; i < n; ++i, ++idx) {
            const PackedPos& p = buf[i];
            int wk = 0, bk = 0;
            bool pawn_bad = false, pc_bad = false;
            for (int sq = 0; sq < 64; ++sq) {
                int pc = get_piece(p, sq);
                if (pc > 12) pc_bad = true;
                else if (pc == 6) ++wk;
                else if (pc == 12) ++bk;
                else if ((pc == 1 || pc == 7) && ((sq >> 3) == 0 || (sq >> 3) == 7)) pawn_bad = true;
            }
            if (wk != 1 || bk != 1) ++bad_kings;
            if (pc_bad) ++bad_piece;
            if (pawn_bad) ++bad_pawn_rank;
            if (p.stm > 1) ++bad_stm;
            else ++stm_cnt[p.stm];
            if (p.result > 2) ++bad_res;
            else ++wdl[p.result];
            if (p.flags & 0x10) ++quiet_cnt;
            if (p.ply < min_ply) min_ply = p.ply;
            if (p.ply > max_ply) max_ply = p.ply;
            sum_ply += p.ply;
            if ((int)samples.size() < num_samples && (idx % step == 0)) {
                samples.push_back(p);
            }
        }
    }

    std::cout << "VERIFY " << path << "\n";
    std::cout << "  sizeof(PackedPos) = " << sizeof(PackedPos) << " bytes\n";
    std::cout << "  file_size         = " << sz << " bytes (mod 36 = " << (sz % 36) << ")\n";
    std::cout << "  positions         = " << count << "\n";
    std::cout << "  bad_kings         = " << bad_kings << "\n";
    std::cout << "  bad_piece_codes   = " << bad_piece << "\n";
    std::cout << "  bad_pawn_ranks    = " << bad_pawn_rank << "\n";
    std::cout << "  bad_stm           = " << bad_stm << "\n";
    std::cout << "  bad_result        = " << bad_res << "\n";
    std::cout << std::fixed << std::setprecision(2);
    std::cout << "  is_quiet          = " << quiet_cnt << " (" << (100.0 * quiet_cnt / count) << "%)\n";
    std::cout << "  stm (W / B)       = " << stm_cnt[0] << " (" << (100.0 * stm_cnt[0] / count) << "%) / "
              << stm_cnt[1] << " (" << (100.0 * stm_cnt[1] / count) << "%)\n";
    std::cout << "  WDL (W / D / B)   = " << wdl[2] << " (" << (100.0 * wdl[2] / count) << "%) / "
              << wdl[1] << " (" << (100.0 * wdl[1] / count) << "%) / "
              << wdl[0] << " (" << (100.0 * wdl[0] / count) << "%)\n";
    std::cout << "  ply min/avg/max   = " << min_ply << " / " << (double(sum_ply) / count) << " / " << max_ply << "\n";
    std::cout << "  samples:\n";
    for (size_t i = 0; i < samples.size(); ++i) {
        std::cout << "    [" << i << "] res=" << (int)samples[i].result
                  << " ply=" << (int)samples[i].ply
                  << " q=" << ((samples[i].flags & 0x10) ? 1 : 0)
                  << " | " << to_fen(samples[i]) << "\n";
    }
    bool ok = (bad_kings == 0 && bad_piece == 0 && bad_pawn_rank == 0 && bad_stm == 0 && bad_res == 0);
    std::cout << "  STATUS            = " << (ok ? "PASS" : "FAIL") << "\n";
    return ok ? 0 : 1;
}

static bool is_all_digits(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    }
    return true;
}

static bool ci_equals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

static void process_pgn_file(const std::string& path, const Config& cfg, Stats& st,
                             std::unordered_set<uint64_t>& seen_games,
                             std::ofstream& train_out, std::ofstream& val_out,
                             std::vector<PackedPos>& train_buf, std::vector<PackedPos>& val_buf) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::cerr << "WARNING: cannot open input PGN: " << path << "\n";
        return;
    }
    // Larger read buffer
    std::vector<char> io_buf(1 << 22);
    in.rdbuf()->pubsetbuf(io_buf.data(), static_cast<std::streamsize>(io_buf.size()));

    auto flush_buf = [](std::ofstream& os, std::vector<PackedPos>& buf) {
        if (!buf.empty()) {
            os.write(reinterpret_cast<const char*>(buf.data()),
                     static_cast<std::streamsize>(buf.size() * sizeof(PackedPos)));
            buf.clear();
        }
    };

    std::string line;
    bool in_moves = false;
    int result = -1; // 0=B, 1=D, 2=W, -1=unknown
    int white_elo = -1, black_elo = -1;
    bool bad_variant = false;
    bool has_fen = false;
    std::string start_fen;
    std::vector<std::string> tokens;
    tokens.reserve(256);
    std::vector<PackedPos> candidates;
    candidates.reserve(128);

    auto finish_game = [&]() {
        if (tokens.empty() && result < 0) {
            in_moves = false;
            return;
        }
        ++st.total_games;
        if (cfg.max_positions > 0 && st.train_pos >= cfg.max_positions) {
            tokens.clear(); in_moves = false; result = -1; white_elo = -1; black_elo = -1;
            bad_variant = false; has_fen = false; start_fen.clear();
            return;
        }
        if (bad_variant) {
            ++st.skipped_variant;
        } else if (result < 0) {
            ++st.skipped_result;
        } else if (cfg.min_elo > 0 && ((white_elo >= 0 && white_elo < cfg.min_elo) ||
                                       (black_elo >= 0 && black_elo < cfg.min_elo))) {
            ++st.skipped_elo;
        } else {
            // Fast movetext hash for exact deduplication (prevents GM cross-file overlap & train/val leak)
            uint64_t ghash = 0xcbf29ce484222325ULL;
            if (has_fen) {
                for (unsigned char c : start_fen) { ghash ^= c; ghash *= 0x100000001b3ULL; }
            }
            for (const auto& tok : tokens) {
                if (tok == "1-0" || tok == "0-1" || tok == "1/2-1/2" || tok == "*") break;
                for (unsigned char c : tok) {
                    if (c == '+' || c == '#' || c == '!' || c == '?') continue;
                    ghash ^= c;
                    ghash *= 0x100000001b3ULL;
                }
                ghash ^= 0xFFULL;
                ghash *= 0x100000001b3ULL;
            }
            ghash = splitmix64(ghash);
            bool is_dup = (tokens.size() >= 6) && !seen_games.insert(ghash).second;
            if (is_dup) {
                ++st.skipped_dup;
                tokens.clear(); in_moves = false; result = -1; white_elo = -1; black_elo = -1;
                bad_variant = false; has_fen = false; start_fen.clear();
                return;
            }

            Board b;
            bool ok = true;
            if (has_fen) {
                if (!b.set_fen(start_fen)) {
                    ok = false;
                    ++st.skipped_fen;
                }
            } else {
                b.set_startpos();
            }

            if (ok) {
                candidates.clear();
                bool san_ok = true;
                uint64_t moves_this_game = 0;
                for (const auto& tok : tokens) {
                    if (tok == "1-0" || tok == "0-1" || tok == "1/2-1/2" || tok == "*") break;
                    bool was_cap = false, was_promo = false;
                    if (!b.parse_and_make_san(tok, was_cap, was_promo)) {
                        san_ok = false;
                        break;
                    }
                    ++moves_this_game;
                    if (b.ply < cfg.min_ply || b.ply > cfg.max_ply) continue;
                    if (b.piece_count < cfg.min_pieces) continue;
                    bool in_chk = b.in_check(b.stm);
                    bool is_quiet = (!was_cap && !was_promo && !in_chk);
                    if (cfg.quiet_only && !is_quiet) continue;
                    candidates.push_back(b.pack(static_cast<uint8_t>(result), is_quiet));
                }
                if (!san_ok) {
                    ++st.skipped_san;
                } else if (candidates.empty()) {
                    ++st.skipped_short;
                } else {
                    ++st.parsed_games;
                    st.total_moves += moves_this_game;

                    // Deterministic subsample if exceeding max_per_game
                    if (cfg.max_per_game > 0 && (int)candidates.size() > cfg.max_per_game) {
                        uint64_t rng = splitmix64(cfg.seed ^ st.total_games);
                        for (int i = 0; i < cfg.max_per_game; ++i) {
                            rng = splitmix64(rng);
                            size_t j = i + (rng % (candidates.size() - i));
                            std::swap(candidates[i], candidates[j]);
                        }
                        candidates.resize(cfg.max_per_game);
                    }

                    uint64_t split_h = splitmix64(cfg.seed ^ ghash);
                    bool is_val = ((int)(split_h % 1000) < cfg.val_permille);
                    if (is_val) {
                        ++st.val_games;
                        for (const auto& p : candidates) {
                            val_buf.push_back(p);
                            ++st.val_pos;
                            ++st.val_wdl[p.result];
                        }
                        if (val_buf.size() >= 16384) flush_buf(val_out, val_buf);
                    } else {
                        ++st.train_games;
                        for (const auto& p : candidates) {
                            if (cfg.max_positions > 0 && st.train_pos >= cfg.max_positions) break;
                            train_buf.push_back(p);
                            ++st.train_pos;
                            ++st.train_wdl[p.result];
                        }
                        if (train_buf.size() >= 32768) flush_buf(train_out, train_buf);
                    }
                }
            }
        }

        tokens.clear();
        in_moves = false;
        result = -1;
        white_elo = -1;
        black_elo = -1;
        bad_variant = false;
        has_fen = false;
        start_fen.clear();
    };

    int brace_depth = 0;
    int paren_depth = 0;

    auto feed_movetext = [&](const std::string& ln) {
        size_t i = 0, n = ln.size();
        while (i < n) {
            char c = ln[i];
            if (brace_depth > 0) {
                if (c == '}') --brace_depth;
                ++i;
                continue;
            }
            if (c == ';') break; // rest of line is comment
            if (c == '{') {
                ++brace_depth;
                ++i;
                continue;
            }
            if (c == '(') {
                ++paren_depth;
                ++i;
                continue;
            }
            if (c == ')') {
                if (paren_depth > 0) --paren_depth;
                ++i;
                continue;
            }
            if (paren_depth > 0) {
                ++i;
                continue;
            }
            if (std::isspace(static_cast<unsigned char>(c)) || c == '.') {
                ++i;
                continue;
            }
            if (i + 4 <= n && ln[i] == 'e' && ln[i + 1] == '.' && ln[i + 2] == 'p' && ln[i + 3] == '.') {
                i += 4;
                continue;
            }
            if (i + 2 <= n && (ln[i] == '!' || ln[i] == '?')) {
                ++i;
                continue;
            }
            // Read token
            size_t start = i;
            while (i < n) {
                char tc = ln[i];
                if (std::isspace(static_cast<unsigned char>(tc)) || tc == '{' || tc == '}' ||
                    tc == '(' || tc == ')' || tc == ';' || tc == '.') {
                    break;
                }
                ++i;
            }
            if (i > start) {
                std::string tok = ln.substr(start, i - start);
                if (tok[0] == '$' || tok[0] == '!' || tok[0] == '?' || tok == "ep" || tok == "--") continue; // NAG/glyph/null
                if (tok == "1-0" || tok == "0-1" || tok == "1/2-1/2" || tok == "*") {
                    // Use result from token if header didn't have one
                    if (result < 0) {
                        if (tok == "1-0") result = 2;
                        else if (tok == "0-1") result = 0;
                        else if (tok == "1/2-1/2") result = 1;
                    }
                    tokens.push_back(tok);
                    brace_depth = 0;
                    paren_depth = 0;
                    finish_game();
                    return;
                }
                if (is_all_digits(tok)) continue; // move number
                // Also handle attached move number like "12.e4" (already split on '.')
                tokens.push_back(std::move(tok));
            }
        }
    };

    while (std::getline(in, line)) {
        if (cfg.max_positions > 0 && st.train_pos >= cfg.max_positions) break;
        if (!line.empty() && line.back() == '\r') line.pop_back();

        // Trim leading spaces
        size_t first = 0;
        while (first < line.size() && (line[first] == ' ' || line[first] == '\t')) ++first;

        if (brace_depth == 0 && paren_depth == 0 && first < line.size() && line[first] == '[') {
            if (in_moves) {
                finish_game();
            }
            // Parse header tag: [Key "Value"]
            size_t sp = line.find(' ', first + 1);
            size_t q1 = line.find('"', first + 1);
            size_t q2 = (q1 != std::string::npos) ? line.rfind('"') : std::string::npos;
            if (sp != std::string::npos && q1 != std::string::npos && q2 != std::string::npos && q2 > q1) {
                std::string key = line.substr(first + 1, sp - (first + 1));
                std::string val = line.substr(q1 + 1, q2 - q1 - 1);
                if (key == "Result") {
                    if (val == "1-0") result = 2;
                    else if (val == "0-1") result = 0;
                    else if (val == "1/2-1/2") result = 1;
                    else result = -1;
                } else if (key == "WhiteElo") {
                    if (!val.empty() && std::isdigit(static_cast<unsigned char>(val[0])))
                        white_elo = std::atoi(val.c_str());
                } else if (key == "BlackElo") {
                    if (!val.empty() && std::isdigit(static_cast<unsigned char>(val[0])))
                        black_elo = std::atoi(val.c_str());
                } else if (key == "Variant") {
                    if (!val.empty() && !ci_equals(val, "Standard") && !ci_equals(val, "Standard chess"))
                        bad_variant = true;
                } else if (key == "FEN") {
                    has_fen = true;
                    start_fen = val;
                }
            }
            continue;
        }

        if (first >= line.size()) {
            // Blank line
            if (in_moves && brace_depth == 0 && paren_depth == 0 && !tokens.empty()) {
                // Keep reading until result token or next '[' header because some PGNs wrap blank lines
                continue;
            }
            continue;
        }

        in_moves = true;
        feed_movetext(line);
    }

    if (in_moves && !tokens.empty()) {
        finish_game();
    }
    flush_buf(train_out, train_buf);
    flush_buf(val_out, val_buf);
}

static void shuffle_bin_inplace(const std::string& path, uint64_t seed) {
    std::error_code ec;
    auto sz = fs::file_size(path, ec);
    if (ec || sz == 0 || (sz % sizeof(PackedPos)) != 0) return;
    uint64_t n = sz / sizeof(PackedPos);
    if (n <= 1) return;
    // Safety cap: don't blow RAM if > 30M positions (~1.08 GB)
    if (n > 30000000ULL) {
        std::cout << "Skipping in-RAM shuffle for " << path << " (" << n << " positions > 30M cap)\n";
        return;
    }
    std::cout << "Shuffling " << path << " (" << n << " positions, "
              << std::fixed << std::setprecision(1) << (sz / (1024.0 * 1024.0)) << " MB)...\n" << std::flush;
    std::vector<PackedPos> data(static_cast<size_t>(n));
    {
        std::ifstream in(path, std::ios::binary);
        in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(sz));
        if (!in) {
            std::cerr << "ERROR: failed reading " << path << " for shuffle\n";
            return;
        }
    }
    std::mt19937_64 rng(seed);
    std::shuffle(data.begin(), data.end(), rng);
    std::string tmp = path + ".shuf.tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(sz));
        out.close();
        if (!out) {
            std::cerr << "ERROR: failed writing shuffled temp " << tmp << "\n";
            return;
        }
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(path, ec);
        fs::rename(tmp, path, ec);
    }
    std::cout << "Shuffled " << path << " cleanly.\n" << std::flush;
}

int main(int argc, char** argv) {
    Config cfg;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto need = [&](const char* name) -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << name << "\n";
                std::exit(1);
            }
            return argv[++i];
        };
        if (a == "--in") {
            while (i + 1 < argc && std::string(argv[i + 1]).rfind("--", 0) != 0) {
                cfg.inputs.push_back(argv[++i]);
            }
        } else if (a == "--in-dir") {
            std::string dir = need("--in-dir");
            std::vector<std::string> found;
            for (const auto& entry : fs::directory_iterator(dir)) {
                if (entry.is_regular_file()) {
                    std::string ext = entry.path().extension().string();
                    if (ci_equals(ext, ".pgn")) found.push_back(entry.path().string());
                }
            }
            std::sort(found.begin(), found.end());
            for (auto& f : found) cfg.inputs.push_back(std::move(f));
        } else if (a == "--out") cfg.out_train = need("--out");
        else if (a == "--val") cfg.out_val = need("--val");
        else if (a == "--stats") cfg.stats_path = need("--stats");
        else if (a == "--min-ply") cfg.min_ply = std::stoi(need("--min-ply"));
        else if (a == "--max-ply") cfg.max_ply = std::stoi(need("--max-ply"));
        else if (a == "--min-pieces") cfg.min_pieces = std::stoi(need("--min-pieces"));
        else if (a == "--max-per-game") cfg.max_per_game = std::stoi(need("--max-per-game"));
        else if (a == "--min-elo") cfg.min_elo = std::stoi(need("--min-elo"));
        else if (a == "--val-pct") cfg.val_permille = static_cast<int>(std::stod(need("--val-pct")) * 10.0 + 0.5);
        else if (a == "--quiet-only") cfg.quiet_only = (std::stoi(need("--quiet-only")) != 0);
        else if (a == "--max-pos") cfg.max_positions = std::stoull(need("--max-pos"));
        else if (a == "--seed") cfg.seed = std::stoull(need("--seed"));
        else if (a == "--no-shuffle") cfg.shuffle = false;
        else if (a == "--verify") cfg.verify_path = need("--verify");
        else if (a == "--samples") cfg.verify_samples = std::stoi(need("--samples"));
        else {
            std::cerr << "Unknown arg: " << a << "\n";
            return 1;
        }
    }

    if (!cfg.verify_path.empty()) {
        return verify_file(cfg.verify_path, cfg.verify_samples);
    }

    if (cfg.inputs.empty()) {
        std::cerr << "No input PGN files specified (--in or --in-dir).\n";
        return 1;
    }

    std::ofstream train_out(cfg.out_train, std::ios::binary | std::ios::trunc);
    std::ofstream val_out(cfg.out_val, std::ios::binary | std::ios::trunc);
    if (!train_out || !val_out) {
        std::cerr << "ERROR: cannot open output files.\n";
        return 1;
    }

    Stats st;
    std::unordered_set<uint64_t> seen_games;
    seen_games.reserve(600000);
    std::vector<PackedPos> train_buf, val_buf;
    train_buf.reserve(32768);
    val_buf.reserve(16384);

    for (size_t i = 0; i < cfg.inputs.size(); ++i) {
        if (cfg.max_positions > 0 && st.train_pos >= cfg.max_positions) break;
        std::cout << "[" << (i + 1) << "/" << cfg.inputs.size() << "] Parsing " << cfg.inputs[i] << "...\n" << std::flush;
        process_pgn_file(cfg.inputs[i], cfg, st, seen_games, train_out, val_out, train_buf, val_buf);
        std::cout << "    running: games=" << st.parsed_games << "/" << st.total_games
                  << " dup=" << st.skipped_dup
                  << " skipped_san=" << st.skipped_san
                  << " train_pos=" << st.train_pos
                  << " val_pos=" << st.val_pos << "\n" << std::flush;
    }

    train_out.close();
    val_out.close();

    if (cfg.shuffle) {
        shuffle_bin_inplace(cfg.out_train, cfg.seed ^ 0xA5A5A5A5ULL);
        shuffle_bin_inplace(cfg.out_val, cfg.seed ^ 0x5A5A5A5AULL);
    }

    std::cout << "DONE\n";
    std::cout << "  total_games     = " << st.total_games << "\n";
    std::cout << "  parsed_games    = " << st.parsed_games << "\n";
    std::cout << "  skipped_result  = " << st.skipped_result << "\n";
    std::cout << "  skipped_variant = " << st.skipped_variant << "\n";
    std::cout << "  skipped_elo     = " << st.skipped_elo << "\n";
    std::cout << "  skipped_fen     = " << st.skipped_fen << "\n";
    std::cout << "  skipped_san     = " << st.skipped_san << "\n";
    std::cout << "  skipped_short   = " << st.skipped_short << "\n";
    std::cout << "  skipped_dup     = " << st.skipped_dup << "\n";
    std::cout << "  train_games     = " << st.train_games << "\n";
    std::cout << "  val_games       = " << st.val_games << "\n";
    std::cout << "  train_pos       = " << st.train_pos << "\n";
    std::cout << "  val_pos         = " << st.val_pos << "\n";
    std::cout << "  train_wdl (W/D/B) = " << st.train_wdl[2] << " / " << st.train_wdl[1] << " / " << st.train_wdl[0] << "\n";
    std::cout << "  val_wdl   (W/D/B) = " << st.val_wdl[2] << " / " << st.val_wdl[1] << " / " << st.val_wdl[0] << "\n";

    if (!cfg.stats_path.empty()) {
        std::ofstream sf(cfg.stats_path, std::ios::trunc);
        if (sf) {
            sf << "{\n"
               << "  \"total_games\": " << st.total_games << ",\n"
               << "  \"parsed_games\": " << st.parsed_games << ",\n"
               << "  \"skipped_result\": " << st.skipped_result << ",\n"
               << "  \"skipped_variant\": " << st.skipped_variant << ",\n"
               << "  \"skipped_elo\": " << st.skipped_elo << ",\n"
               << "  \"skipped_fen\": " << st.skipped_fen << ",\n"
               << "  \"skipped_san\": " << st.skipped_san << ",\n"
               << "  \"skipped_short\": " << st.skipped_short << ",\n"
               << "  \"skipped_dup\": " << st.skipped_dup << ",\n"
               << "  \"total_moves\": " << st.total_moves << ",\n"
               << "  \"train_games\": " << st.train_games << ",\n"
               << "  \"val_games\": " << st.val_games << ",\n"
               << "  \"train_positions\": " << st.train_pos << ",\n"
               << "  \"val_positions\": " << st.val_pos << ",\n"
               << "  \"train_wdl\": {\"white_win\": " << st.train_wdl[2]
               << ", \"draw\": " << st.train_wdl[1]
               << ", \"black_win\": " << st.train_wdl[0] << "},\n"
               << "  \"val_wdl\": {\"white_win\": " << st.val_wdl[2]
               << ", \"draw\": " << st.val_wdl[1]
               << ", \"black_win\": " << st.val_wdl[0] << "},\n"
               << "  \"train_file_bytes\": " << (st.train_pos * sizeof(PackedPos)) << ",\n"
               << "  \"val_file_bytes\": " << (st.val_pos * sizeof(PackedPos)) << "\n"
               << "}\n";
        }
    }

    return 0;
}
