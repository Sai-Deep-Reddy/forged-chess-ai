#include "movegen.h"
#include "bitboard.h"
#include "position.h"

namespace chess {

namespace {

inline void add_promotions(MoveList& list, int from, int to) {
    list.push(make_move(from, to, QUEEN));
    list.push(make_move(from, to, ROOK));
    list.push(make_move(from, to, BISHOP));
    list.push(make_move(from, to, KNIGHT));
}

} // namespace

void generate_pseudo_legal(const Position& pos, MoveList& list, bool captures_only) {
    list.count = 0;
    Color us = pos.stm;
    Color them = ~us;
    Bitboard occ_us = pos.occ[us];
    Bitboard occ_them = pos.occ[them];
    Bitboard occ_all = pos.occ_all;
    Bitboard empty = ~occ_all;
    Bitboard occ_them_no_king = occ_them & ~pos.pieces[them][KING];
    Bitboard targets = (captures_only ? occ_them : ~occ_us) & ~pos.pieces[them][KING];

    // 1. Pawns
    Bitboard pawns = pos.pieces[us][PAWN];
    if (us == WHITE) {
        Bitboard promo_pawns = pawns & RANK_7;
        Bitboard normal_pawns = pawns & ~RANK_7;

        if (!captures_only) {
            // Single push (non-promo)
            Bitboard single = (normal_pawns << 8) & empty;
            Bitboard bb = single;
            while (bb) {
                int to = pop_lsb(bb);
                list.push(make_move(to - 8, to));
            }
            // Double push
            Bitboard dbl = ((single & RANK_3) << 8) & empty;
            while (dbl) {
                int to = pop_lsb(dbl);
                list.push(make_move(to - 16, to, 0, MF_DOUBLE_PUSH));
            }
        }

        // Push promotions (included in captures_only too for quiescence)
        Bitboard promo_push = (promo_pawns << 8) & empty;
        while (promo_push) {
            int to = pop_lsb(promo_push);
            add_promotions(list, to - 8, to);
        }

        // Captures (non-promo)
        Bitboard cap_l = ((normal_pawns & NOT_FILE_A) << 7) & occ_them_no_king;
        while (cap_l) {
            int to = pop_lsb(cap_l);
            list.push(make_move(to - 7, to));
        }
        Bitboard cap_r = ((normal_pawns & NOT_FILE_H) << 9) & occ_them_no_king;
        while (cap_r) {
            int to = pop_lsb(cap_r);
            list.push(make_move(to - 9, to));
        }

        // Capture promotions
        Bitboard pcap_l = ((promo_pawns & NOT_FILE_A) << 7) & occ_them_no_king;
        while (pcap_l) {
            int to = pop_lsb(pcap_l);
            add_promotions(list, to - 7, to);
        }
        Bitboard pcap_r = ((promo_pawns & NOT_FILE_H) << 9) & occ_them_no_king;
        while (pcap_r) {
            int to = pop_lsb(pcap_r);
            add_promotions(list, to - 9, to);
        }

        // En passant
        if (pos.ep_sq >= 0) {
            Bitboard ep_attackers = pawn_attacks[BLACK][pos.ep_sq] & normal_pawns;
            while (ep_attackers) {
                int from = pop_lsb(ep_attackers);
                list.push(make_move(from, pos.ep_sq, 0, MF_EP));
            }
        }
    } else {
        Bitboard promo_pawns = pawns & RANK_2;
        Bitboard normal_pawns = pawns & ~RANK_2;

        if (!captures_only) {
            // Single push (non-promo)
            Bitboard single = (normal_pawns >> 8) & empty;
            Bitboard bb = single;
            while (bb) {
                int to = pop_lsb(bb);
                list.push(make_move(to + 8, to));
            }
            // Double push
            Bitboard dbl = ((single & RANK_6) >> 8) & empty;
            while (dbl) {
                int to = pop_lsb(dbl);
                list.push(make_move(to + 16, to, 0, MF_DOUBLE_PUSH));
            }
        }

        // Push promotions
        Bitboard promo_push = (promo_pawns >> 8) & empty;
        while (promo_push) {
            int to = pop_lsb(promo_push);
            add_promotions(list, to + 8, to);
        }

        // Captures (non-promo)
        Bitboard cap_r = ((normal_pawns & NOT_FILE_H) >> 7) & occ_them_no_king;
        while (cap_r) {
            int to = pop_lsb(cap_r);
            list.push(make_move(to + 7, to));
        }
        Bitboard cap_l = ((normal_pawns & NOT_FILE_A) >> 9) & occ_them_no_king;
        while (cap_l) {
            int to = pop_lsb(cap_l);
            list.push(make_move(to + 9, to));
        }

        // Capture promotions
        Bitboard pcap_r = ((promo_pawns & NOT_FILE_H) >> 7) & occ_them_no_king;
        while (pcap_r) {
            int to = pop_lsb(pcap_r);
            add_promotions(list, to + 7, to);
        }
        Bitboard pcap_l = ((promo_pawns & NOT_FILE_A) >> 9) & occ_them_no_king;
        while (pcap_l) {
            int to = pop_lsb(pcap_l);
            add_promotions(list, to + 9, to);
        }

        // En passant
        if (pos.ep_sq >= 0) {
            Bitboard ep_attackers = pawn_attacks[WHITE][pos.ep_sq] & normal_pawns;
            while (ep_attackers) {
                int from = pop_lsb(ep_attackers);
                list.push(make_move(from, pos.ep_sq, 0, MF_EP));
            }
        }
    }

    // 2. Knights
    Bitboard knights = pos.pieces[us][KNIGHT];
    while (knights) {
        int from = pop_lsb(knights);
        Bitboard atk = knight_attacks[from] & targets;
        while (atk) list.push(make_move(from, pop_lsb(atk)));
    }

    // 3. Bishops
    Bitboard bishops = pos.pieces[us][BISHOP];
    while (bishops) {
        int from = pop_lsb(bishops);
        Bitboard atk = get_bishop_attacks(from, occ_all) & targets;
        while (atk) list.push(make_move(from, pop_lsb(atk)));
    }

    // 4. Rooks
    Bitboard rooks = pos.pieces[us][ROOK];
    while (rooks) {
        int from = pop_lsb(rooks);
        Bitboard atk = get_rook_attacks(from, occ_all) & targets;
        while (atk) list.push(make_move(from, pop_lsb(atk)));
    }

    // 5. Queens
    Bitboard queens = pos.pieces[us][QUEEN];
    while (queens) {
        int from = pop_lsb(queens);
        Bitboard atk = get_queen_attacks(from, occ_all) & targets;
        while (atk) list.push(make_move(from, pop_lsb(atk)));
    }

    // 6. King
    int ksq = lsb(pos.pieces[us][KING]);
    Bitboard kat = king_attacks[ksq] & targets;
    while (kat) list.push(make_move(ksq, pop_lsb(kat)));

    // 7. Castling (quiet only)
    if (!captures_only && pos.castling) {
        if (us == WHITE) {
            if ((pos.castling & WK_CASTLE) &&
                !(occ_all & (sq_bb(5) | sq_bb(6))) &&
                !pos.is_attacked(4, BLACK) &&
                !pos.is_attacked(5, BLACK) &&
                !pos.is_attacked(6, BLACK)) {
                list.push(make_move(4, 6, 0, MF_CASTLE));
            }
            if ((pos.castling & WQ_CASTLE) &&
                !(occ_all & (sq_bb(1) | sq_bb(2) | sq_bb(3))) &&
                !pos.is_attacked(4, BLACK) &&
                !pos.is_attacked(3, BLACK) &&
                !pos.is_attacked(2, BLACK)) {
                list.push(make_move(4, 2, 0, MF_CASTLE));
            }
        } else {
            if ((pos.castling & BK_CASTLE) &&
                !(occ_all & (sq_bb(61) | sq_bb(62))) &&
                !pos.is_attacked(60, WHITE) &&
                !pos.is_attacked(61, WHITE) &&
                !pos.is_attacked(62, WHITE)) {
                list.push(make_move(60, 62, 0, MF_CASTLE));
            }
            if ((pos.castling & BQ_CASTLE) &&
                !(occ_all & (sq_bb(57) | sq_bb(58) | sq_bb(59))) &&
                !pos.is_attacked(60, WHITE) &&
                !pos.is_attacked(59, WHITE) &&
                !pos.is_attacked(58, WHITE)) {
                list.push(make_move(60, 58, 0, MF_CASTLE));
            }
        }
    }
}

void generate_legal(Position& pos, MoveList& list) {
    MoveList pseudo;
    generate_pseudo_legal(pos, pseudo, false);
    list.count = 0;

    // Temporarily disable NNUE tracking while filtering legal moves
    bool saved_track = pos.track_nnue;
    pos.track_nnue = false;

    for (int i = 0; i < pseudo.count; ++i) {
        Move m = pseudo.moves[i];
        if (pos.make_move(m)) {
            list.push(m);
            pos.unmake_move(m);
        }
    }

    pos.track_nnue = saved_track;
}

} // namespace chess
