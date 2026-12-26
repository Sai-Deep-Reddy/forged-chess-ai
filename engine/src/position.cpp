#include "position.h"
#include "movegen.h"
#include "zobrist.h"

#include <cstdlib>
#include <cstring>
#include <sstream>

namespace chess {

Position::Position() {
    clear();
}

Position::~Position() {
    if (acc_stack) {
#if defined(_MSC_VER) || defined(_WIN32)
        _aligned_free(acc_stack);
#else
        std::free(acc_stack);
#endif
        acc_stack = nullptr;
    }
}

void Position::ensure_acc_stack() {
    if (!acc_stack) {
        size_t bytes = sizeof(Accumulator) * (MAX_GAME_PLY + 8);
#if defined(_MSC_VER) || defined(_WIN32)
        acc_stack = static_cast<Accumulator*>(_aligned_malloc(bytes, 32));
#else
        acc_stack = static_cast<Accumulator*>(std::aligned_alloc(32, bytes));
#endif
    }
}

void Position::attach_nnue(const NNUE* n, bool enable) {
    nnue = n;
    track_nnue = (n != nullptr && n->is_loaded() && enable);
    if (track_nnue) {
        ensure_acc_stack();
        acc_ply = 0;
        nnue->refresh(*this, acc_stack[0]);
    }
}

void Position::refresh_nnue() {
    if (nnue && nnue->is_loaded() && track_nnue) {
        ensure_acc_stack();
        acc_ply = 0;
        nnue->refresh(*this, acc_stack[0]);
    }
}

void Position::clear() {
    std::memset(pieces, 0, sizeof(pieces));
    occ[0] = occ[1] = occ_all = 0;
    for (int i = 0; i < 64; ++i) mailbox[i] = NO_PIECE;
    stm = WHITE;
    castling = 0;
    ep_sq = -1;
    halfmove = 0;
    fullmove = 1;
    hash = 0;
    game_ply = 0;
    acc_ply = 0;
}

void Position::put_piece(Piece p, int sq) {
    Color c = piece_color(p);
    PieceType pt = piece_type(p);
    Bitboard b = sq_bb(sq);
    pieces[c][pt] |= b;
    occ[c] |= b;
    occ_all |= b;
    mailbox[sq] = p;
    hash ^= zobrist::piece_keys[p][sq];
}

void Position::remove_piece(int sq) {
    Piece p = mailbox[sq];
    Color c = piece_color(p);
    PieceType pt = piece_type(p);
    Bitboard b = sq_bb(sq);
    pieces[c][pt] ^= b;
    occ[c] ^= b;
    occ_all ^= b;
    mailbox[sq] = NO_PIECE;
    hash ^= zobrist::piece_keys[p][sq];
}

void Position::move_piece(int from, int to) {
    Piece p = mailbox[from];
    Color c = piece_color(p);
    PieceType pt = piece_type(p);
    Bitboard move_bb = sq_bb(from) | sq_bb(to);
    pieces[c][pt] ^= move_bb;
    occ[c] ^= move_bb;
    occ_all ^= move_bb;
    mailbox[from] = NO_PIECE;
    mailbox[to] = p;
    hash ^= zobrist::piece_keys[p][from] ^ zobrist::piece_keys[p][to];
}

uint64_t Position::compute_hash() const {
    uint64_t h = 0;
    for (int sq = 0; sq < 64; ++sq) {
        if (mailbox[sq] != NO_PIECE) h ^= zobrist::piece_keys[mailbox[sq]][sq];
    }
    h ^= zobrist::castle_keys[castling];
    if (ep_sq >= 0) h ^= zobrist::ep_keys[file_of(ep_sq)];
    if (stm == BLACK) h ^= zobrist::side_key;
    return h;
}

bool Position::set_fen(const std::string& fen) {
    clear();
    std::istringstream iss(fen);
    std::string board, turn, castle, ep;
    if (!(iss >> board >> turn >> castle >> ep)) return false;
    if (!(iss >> halfmove)) halfmove = 0;
    if (!(iss >> fullmove)) fullmove = 1;

    int r = 7, f = 0;
    for (char ch : board) {
        if (ch == '/') {
            --r;
            f = 0;
        } else if (ch >= '1' && ch <= '8') {
            f += ch - '0';
        } else {
            if (r < 0 || r > 7 || f < 0 || f > 7) return false;
            Piece p = NO_PIECE;
            switch (ch) {
                case 'P': p = WP; break;
                case 'N': p = WN; break;
                case 'B': p = WB; break;
                case 'R': p = WR; break;
                case 'Q': p = WQ; break;
                case 'K': p = WK; break;
                case 'p': p = BP; break;
                case 'n': p = BN; break;
                case 'b': p = BB; break;
                case 'r': p = BR; break;
                case 'q': p = BQ; break;
                case 'k': p = BK; break;
                default: return false;
            }
            put_piece(p, make_sq(f, r));
            ++f;
        }
    }

    if (pieces[WHITE][KING] == 0 || pieces[BLACK][KING] == 0) return false;

    stm = (turn == "w") ? WHITE : BLACK;
    for (char ch : castle) {
        if (ch == 'K') castling |= WK_CASTLE;
        else if (ch == 'Q') castling |= WQ_CASTLE;
        else if (ch == 'k') castling |= BK_CASTLE;
        else if (ch == 'q') castling |= BQ_CASTLE;
    }
    if (ep != "-" && ep.size() == 2) {
        ep_sq = str_to_sq(ep);
    } else {
        ep_sq = -1;
    }

    hash = compute_hash();
    game_ply = 0;
    acc_ply = 0;

    if (track_nnue && nnue && nnue->is_loaded()) {
        ensure_acc_stack();
        nnue->refresh(*this, acc_stack[0]);
    }
    return true;
}

std::string Position::to_fen() const {
    std::string fen;
    for (int r = 7; r >= 0; --r) {
        int empty = 0;
        for (int f = 0; f < 8; ++f) {
            Piece p = mailbox[make_sq(f, r)];
            if (p == NO_PIECE) {
                ++empty;
            } else {
                if (empty) { fen.push_back(char('0' + empty)); empty = 0; }
                constexpr char pchars[] = "PNBRQKpnbrqk";
                fen.push_back(pchars[p]);
            }
        }
        if (empty) fen.push_back(char('0' + empty));
        if (r > 0) fen.push_back('/');
    }
    fen += (stm == WHITE) ? " w " : " b ";
    if (castling == 0) {
        fen.push_back('-');
    } else {
        if (castling & WK_CASTLE) fen.push_back('K');
        if (castling & WQ_CASTLE) fen.push_back('Q');
        if (castling & BK_CASTLE) fen.push_back('k');
        if (castling & BQ_CASTLE) fen.push_back('q');
    }
    fen.push_back(' ');
    fen += (ep_sq >= 0) ? sq_to_str(ep_sq) : "-";
    fen.push_back(' ');
    fen += std::to_string(halfmove);
    fen.push_back(' ');
    fen += std::to_string(fullmove);
    return fen;
}

std::string Position::ascii() const {
    std::ostringstream oss;
    constexpr char pchars[] = "PNBRQKpnbrqk.";
    oss << "\n +---+---+---+---+---+---+---+---+\n";
    for (int r = 7; r >= 0; --r) {
        oss << " |";
        for (int f = 0; f < 8; ++f) {
            Piece p = mailbox[make_sq(f, r)];
            oss << ' ' << pchars[p] << " |";
        }
        oss << ' ' << (r + 1) << "\n +---+---+---+---+---+---+---+---+\n";
    }
    oss << "   a   b   c   d   e   f   g   h\n\n";
    oss << "FEN: " << to_fen() << "\n";
    oss << "Key: 0x" << std::hex << hash << std::dec << "\n";
    return oss.str();
}

bool Position::is_attacked(int sq, Color by) const {
    if (pawn_attacks[~by][sq] & pieces[by][PAWN]) return true;
    if (knight_attacks[sq] & pieces[by][KNIGHT]) return true;
    if (king_attacks[sq] & pieces[by][KING]) return true;
    Bitboard diag = get_bishop_attacks(sq, occ_all);
    if (diag & (pieces[by][BISHOP] | pieces[by][QUEEN])) return true;
    Bitboard orth = get_rook_attacks(sq, occ_all);
    if (orth & (pieces[by][ROOK] | pieces[by][QUEEN])) return true;
    return false;
}

// Castling rights mask cleared when a piece leaves/lands on a square
static constexpr uint8_t CASTLE_MASK[64] = {
    13, 15, 15, 15, 12, 15, 15, 14, // rank 1: a1(WQ=2), e1(WK|WQ=3), h1(WK=1)
    15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15,
     7, 15, 15, 15,  3, 15, 15, 11  // rank 8: a8(BQ=8), e8(BK|BQ=12), h8(BK=4)
};

bool Position::make_move(Move m) {
    StateInfo& st = history[game_ply];
    st.castling = castling;
    st.ep_sq = static_cast<int8_t>(ep_sq);
    st.halfmove = static_cast<uint16_t>(halfmove);
    st.hash = hash;
    st.move = m;
    st.used_nnue = track_nnue && nnue && nnue->is_loaded();

    Color us = stm;
    Color them = ~us;
    int from = move_from(m);
    int to = move_to(m);
    int promo = move_promo(m);
    MoveFlag flag = move_flag(m);

    Piece moved = mailbox[from];
    PieceType moved_pt = piece_type(moved);
    Piece captured = (flag == MF_EP) ? make_piece(them, PAWN) : mailbox[to];
    if (captured != NO_PIECE && piece_type(captured) == KING) return false;
    st.captured = captured;

    DirtyPiece dp;
    if (st.used_nnue) dp.clear();

    // Remove old ep hash
    if (ep_sq >= 0) {
        hash ^= zobrist::ep_keys[file_of(ep_sq)];
        ep_sq = -1;
    }

    // Remove old castling hash
    hash ^= zobrist::castle_keys[castling];

    halfmove++;
    if (moved_pt == PAWN || captured != NO_PIECE) halfmove = 0;

    if (flag == MF_EP) {
        int cap_sq = (us == WHITE) ? (to - 8) : (to + 8);
        remove_piece(cap_sq);
        move_piece(from, to);
        if (st.used_nnue) {
            dp.add_sub(them, PAWN, cap_sq);
            dp.add_sub(us, PAWN, from);
            dp.add_add(us, PAWN, to);
        }
    } else if (flag == MF_CASTLE) {
        move_piece(from, to);
        int r_from, r_to;
        if (to == 6) { r_from = 7; r_to = 5; }       // WK e1->g1, rook h1->f1
        else if (to == 2) { r_from = 0; r_to = 3; }  // WQ e1->c1, rook a1->d1
        else if (to == 62) { r_from = 63; r_to = 61; } // BK e8->g8, rook h8->f8
        else { r_from = 56; r_to = 59; }             // BQ e8->c8, rook a8->d8
        move_piece(r_from, r_to);
        if (st.used_nnue) {
            dp.add_sub(us, KING, from);
            dp.add_sub(us, ROOK, r_from);
            dp.add_add(us, KING, to);
            dp.add_add(us, ROOK, r_to);
        }
    } else {
        if (captured != NO_PIECE) {
            remove_piece(to);
            if (st.used_nnue) dp.add_sub(them, piece_type(captured), to);
        }
        if (promo) {
            PieceType promo_pt = static_cast<PieceType>(promo);
            remove_piece(from);
            put_piece(make_piece(us, promo_pt), to);
            if (st.used_nnue) {
                dp.add_sub(us, PAWN, from);
                dp.add_add(us, promo_pt, to);
            }
        } else {
            move_piece(from, to);
            if (st.used_nnue) {
                dp.add_sub(us, moved_pt, from);
                dp.add_add(us, moved_pt, to);
            }
            if (flag == MF_DOUBLE_PUSH) {
                ep_sq = (us == WHITE) ? (from + 8) : (from - 8);
                hash ^= zobrist::ep_keys[file_of(ep_sq)];
            }
        }
    }

    castling &= CASTLE_MASK[from] & CASTLE_MASK[to];
    hash ^= zobrist::castle_keys[castling];

    stm = them;
    hash ^= zobrist::side_key;
    if (us == BLACK) fullmove++;

    game_ply++;

    // Check legality: moving side's king cannot be left attacked
    if (is_attacked(king_sq(us), them)) {
        // Temporarily mark used_nnue false so unmake doesn't decrement acc_ply we haven't pushed
        st.used_nnue = false;
        unmake_move(m);
        return false;
    }

    if (st.used_nnue) {
        nnue->apply_delta(acc_stack[acc_ply], acc_stack[acc_ply + 1], dp);
        acc_ply++;
    }
    return true;
}

void Position::unmake_move(Move m) {
    game_ply--;
    const StateInfo& st = history[game_ply];

    Color them = stm;
    Color us = ~them;
    stm = us;
    if (us == BLACK) fullmove--;

    int from = move_from(m);
    int to = move_to(m);
    int promo = move_promo(m);
    MoveFlag flag = move_flag(m);

    if (flag == MF_EP) {
        // Restore pawn from to -> from, restore captured pawn on cap_sq
        Piece pawn = mailbox[to];
        Bitboard mv = sq_bb(from) | sq_bb(to);
        pieces[us][PAWN] ^= mv;
        occ[us] ^= mv;
        occ_all ^= mv;
        mailbox[from] = pawn;
        mailbox[to] = NO_PIECE;

        int cap_sq = (us == WHITE) ? (to - 8) : (to + 8);
        Bitboard cb = sq_bb(cap_sq);
        pieces[them][PAWN] |= cb;
        occ[them] |= cb;
        occ_all |= cb;
        mailbox[cap_sq] = make_piece(them, PAWN);
    } else if (flag == MF_CASTLE) {
        Bitboard kmv = sq_bb(from) | sq_bb(to);
        pieces[us][KING] ^= kmv;
        occ[us] ^= kmv;
        occ_all ^= kmv;
        mailbox[from] = make_piece(us, KING);
        mailbox[to] = NO_PIECE;

        int r_from, r_to;
        if (to == 6) { r_from = 7; r_to = 5; }
        else if (to == 2) { r_from = 0; r_to = 3; }
        else if (to == 62) { r_from = 63; r_to = 61; }
        else { r_from = 56; r_to = 59; }
        Bitboard rmv = sq_bb(r_from) | sq_bb(r_to);
        pieces[us][ROOK] ^= rmv;
        occ[us] ^= rmv;
        occ_all ^= rmv;
        mailbox[r_from] = make_piece(us, ROOK);
        mailbox[r_to] = NO_PIECE;
    } else if (promo) {
        PieceType promo_pt = static_cast<PieceType>(promo);
        Bitboard tb = sq_bb(to);
        pieces[us][promo_pt] ^= tb;
        occ[us] ^= tb;
        occ_all ^= tb;
        mailbox[to] = NO_PIECE;

        Bitboard fb = sq_bb(from);
        pieces[us][PAWN] |= fb;
        occ[us] |= fb;
        occ_all |= fb;
        mailbox[from] = make_piece(us, PAWN);

        if (st.captured != NO_PIECE) {
            PieceType cpt = piece_type(st.captured);
            pieces[them][cpt] |= tb;
            occ[them] |= tb;
            occ_all |= tb;
            mailbox[to] = st.captured;
        }
    } else {
        Piece moved = mailbox[to];
        PieceType moved_pt = piece_type(moved);
        Bitboard mv = sq_bb(from) | sq_bb(to);
        pieces[us][moved_pt] ^= mv;
        occ[us] ^= mv;
        occ_all ^= mv;
        mailbox[from] = moved;
        mailbox[to] = NO_PIECE;

        if (st.captured != NO_PIECE) {
            Bitboard tb = sq_bb(to);
            PieceType cpt = piece_type(st.captured);
            pieces[them][cpt] |= tb;
            occ[them] |= tb;
            occ_all |= tb;
            mailbox[to] = st.captured;
        }
    }

    castling = st.castling;
    ep_sq = st.ep_sq;
    halfmove = st.halfmove;
    hash = st.hash;

    if (st.used_nnue) {
        acc_ply--;
    }
}

void Position::make_null() {
    StateInfo& st = history[game_ply];
    st.castling = castling;
    st.ep_sq = static_cast<int8_t>(ep_sq);
    st.halfmove = static_cast<uint16_t>(halfmove);
    st.captured = NO_PIECE;
    st.hash = hash;
    st.move = MOVE_NONE;
    st.used_nnue = false;

    if (ep_sq >= 0) {
        hash ^= zobrist::ep_keys[file_of(ep_sq)];
        ep_sq = -1;
    }
    stm = ~stm;
    hash ^= zobrist::side_key;
    halfmove++;
    game_ply++;
}

void Position::unmake_null() {
    game_ply--;
    const StateInfo& st = history[game_ply];
    stm = ~stm;
    castling = st.castling;
    ep_sq = st.ep_sq;
    halfmove = st.halfmove;
    hash = st.hash;
}

bool Position::is_repetition(int count_needed) const {
    int count = 1;
    int stop = std::max(0, game_ply - halfmove);
    for (int i = game_ply - 2; i >= stop; i -= 2) {
        if (history[i].hash == hash) {
            ++count;
            if (count >= count_needed) return true;
        }
    }
    return false;
}

bool Position::is_insufficient_material() const {
    // Any pawns, rooks, or queens -> sufficient
    if (pieces[WHITE][PAWN] | pieces[BLACK][PAWN] |
        pieces[WHITE][ROOK] | pieces[BLACK][ROOK] |
        pieces[WHITE][QUEEN] | pieces[BLACK][QUEEN]) {
        return false;
    }
    int wn = popcount(pieces[WHITE][KNIGHT]);
    int wb = popcount(pieces[WHITE][BISHOP]);
    int bn = popcount(pieces[BLACK][KNIGHT]);
    int bb = popcount(pieces[BLACK][BISHOP]);
    int total_minor = wn + wb + bn + bb;

    if (total_minor <= 1) return true; // K vs K, K+N vs K, K+B vs K
    if (total_minor == 2 && wb == 1 && bb == 1) {
        // K+B vs K+B on same color squares
        int wsq = lsb(pieces[WHITE][BISHOP]);
        int bsq = lsb(pieces[BLACK][BISHOP]);
        int wcol = (rank_of(wsq) + file_of(wsq)) & 1;
        int bcol = (rank_of(bsq) + file_of(bsq)) & 1;
        return wcol == bcol;
    }
    return false;
}

GameStatus Position::game_status(bool has_legal_moves) const {
    if (!has_legal_moves) {
        return in_check() ? GameStatus::CHECKMATE : GameStatus::STALEMATE;
    }
    if (halfmove >= 100) return GameStatus::DRAW_50;
    if (is_repetition(3)) return GameStatus::DRAW_REP;
    if (is_insufficient_material()) return GameStatus::DRAW_MATERIAL;
    return GameStatus::PLAYING;
}

Move Position::parse_uci_move(const std::string& uci) const {
    if (uci.size() < 4) return MOVE_NONE;
    int from = str_to_sq(uci, 0);
    int to = str_to_sq(uci, 2);
    if (from < 0 || to < 0) return MOVE_NONE;
    int promo = 0;
    if (uci.size() >= 5) {
        char pc = uci[4];
        if (pc == 'n' || pc == 'N') promo = KNIGHT;
        else if (pc == 'b' || pc == 'B') promo = BISHOP;
        else if (pc == 'r' || pc == 'R') promo = ROOK;
        else if (pc == 'q' || pc == 'Q') promo = QUEEN;
    }

    MoveList list;
    generate_pseudo_legal(*this, list, false);
    for (int i = 0; i < list.count; ++i) {
        Move m = list.moves[i];
        if (move_from(m) == from && move_to(m) == to && move_promo(m) == promo) {
            return m;
        }
    }
    return MOVE_NONE;
}

} // namespace chess
