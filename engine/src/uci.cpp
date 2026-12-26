#include "uci.h"
#include "eval.h"
#include "movegen.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <random>
#include <sstream>
#include <vector>

namespace chess {

namespace {

std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

UCIEngine::UCIEngine(const std::string& exe_dir) : exe_dir_(exe_dir) {
    pos_.set_fen(START_FEN);
}

UCIEngine::~UCIEngine() {
    stop_search_thread();
}

void UCIEngine::stop_search_thread() {
    searcher_.request_stop();
    if (search_thread_.joinable()) {
        search_thread_.join();
    }
}

std::string UCIEngine::find_default_nnue() const {
    namespace fs = std::filesystem;
    std::vector<fs::path> candidates = {
        fs::path("models") / "nnue.bin",
        fs::path(exe_dir_) / ".." / "models" / "nnue.bin",
        fs::path(exe_dir_) / "models" / "nnue.bin"
    };
    for (const auto& p : candidates) {
        std::error_code ec;
        if (fs::exists(p, ec) && fs::is_regular_file(p, ec)) {
            return p.string();
        }
    }
    return "";
}

bool UCIEngine::try_load_nnue(const std::string& path, bool quiet) {
    std::string err;
    if (nnue_.load(path, &err)) {
        eval_file_ = path;
        use_nnue_ = true;
        pos_.attach_nnue(&nnue_, true);
        if (!quiet) {
            std::cout << "info string Loaded NNUE from " << path << '\n' << std::flush;
        }
        return true;
    }
    if (!quiet) {
        std::cout << "info string Failed to load NNUE (" << err << "); using PeSTO fallback\n" << std::flush;
    }
    return false;
}

void UCIEngine::init_from_args(int argc, char* argv[]) {
    std::string cli_nnue_path;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--pesto") {
            force_pesto_ = true;
        } else if (arg == "--nnue" && i + 1 < argc) {
            cli_nnue_path = argv[++i];
        }
    }

    if (force_pesto_) {
        use_nnue_ = false;
        pos_.attach_nnue(nullptr, false);
        return;
    }

    if (!cli_nnue_path.empty()) {
        if (!try_load_nnue(cli_nnue_path, false)) {
            use_nnue_ = false;
            pos_.attach_nnue(nullptr, false);
        }
        return;
    }

    std::string auto_path = find_default_nnue();
    if (!auto_path.empty()) {
        try_load_nnue(auto_path, true);
    } else {
        use_nnue_ = false;
        pos_.attach_nnue(nullptr, false);
    }
}

void UCIEngine::handle_uci() {
    std::cout << "id name FORGED Chess AI 1.0\n"
              << "id author FORGED Team\n"
              << "option name Hash type spin default " << hash_mb_ << " min 1 max 512\n"
              << "option name EvalFile type string default " << eval_file_ << "\n"
              << "option name UseNNUE type check default " << (use_nnue_ ? "true" : "false") << "\n"
              << "uciok\n" << std::flush;
}

void UCIEngine::handle_setoption(const std::string& line) {
    stop_search_thread();

    size_t name_pos = line.find("name ");
    if (name_pos == std::string::npos) return;
    size_t val_pos = line.find(" value ", name_pos + 5);

    std::string name = (val_pos == std::string::npos)
                           ? trim(line.substr(name_pos + 5))
                           : trim(line.substr(name_pos + 5, val_pos - (name_pos + 5)));
    std::string value = (val_pos == std::string::npos) ? "" : trim(line.substr(val_pos + 7));
    std::string lname = to_lower(name);

    if (lname == "hash") {
        try {
            int mb = std::stoi(value);
            hash_mb_ = std::clamp(mb, 1, 512);
            searcher_.set_hash_mb(static_cast<size_t>(hash_mb_));
        } catch (...) {}
    } else if (lname == "evalfile") {
        if (!value.empty() && value != "<empty>") {
            if (!try_load_nnue(value, false)) {
                use_nnue_ = false;
                pos_.attach_nnue(nullptr, false);
            }
        }
    } else if (lname == "usennue") {
        std::string lv = to_lower(value);
        if (lv == "true" || lv == "1") {
            if (nnue_.is_loaded()) {
                use_nnue_ = true;
                pos_.attach_nnue(&nnue_, true);
            } else {
                // Attempt loading current eval_file_ or auto path
                std::string candidate = eval_file_;
                if (!try_load_nnue(candidate, true)) {
                    std::string auto_p = find_default_nnue();
                    if (!auto_p.empty()) try_load_nnue(auto_p, true);
                }
                if (!nnue_.is_loaded()) {
                    use_nnue_ = false;
                    pos_.attach_nnue(nullptr, false);
                    std::cout << "info string UseNNUE requested but no valid NNUE file loaded; staying on PeSTO\n" << std::flush;
                }
            }
        } else {
            use_nnue_ = false;
            pos_.attach_nnue(&nnue_, false);
        }
    }
}

void UCIEngine::handle_position(const std::string& line) {
    stop_search_thread();

    std::istringstream iss(line);
    std::string token;
    iss >> token; // "position"
    if (!(iss >> token)) return;

    if (token == "startpos") {
        pos_.set_fen(START_FEN);
        iss >> token; // optional "moves"
    } else if (token == "fen") {
        std::string fen;
        int parts = 0;
        while (parts < 6 && (iss >> token)) {
            if (token == "moves") break;
            if (!fen.empty()) fen.push_back(' ');
            fen += token;
            ++parts;
        }
        pos_.set_fen(fen);
        if (token != "moves") iss >> token;
    } else {
        return;
    }

    if (token == "moves") {
        std::string uci_mv;
        while (iss >> uci_mv) {
            Move m = pos_.parse_uci_move(uci_mv);
            if (m != MOVE_NONE) {
                pos_.make_move(m);
            }
        }
    }
}

void UCIEngine::handle_go(const std::string& line) {
    stop_search_thread();

    std::istringstream iss(line);
    std::string token;
    iss >> token; // "go"

    SearchLimits limits;
    int64_t wtime = -1, btime = -1, winc = 0, binc = 0;
    int movestogo = 0;

    while (iss >> token) {
        if (token == "depth") {
            iss >> limits.depth;
        } else if (token == "movetime") {
            iss >> limits.movetime_ms;
        } else if (token == "wtime") {
            iss >> wtime;
        } else if (token == "btime") {
            iss >> btime;
        } else if (token == "winc") {
            iss >> winc;
        } else if (token == "binc") {
            iss >> binc;
        } else if (token == "movestogo") {
            iss >> movestogo;
        } else if (token == "infinite") {
            limits.infinite = true;
        }
    }

    if (limits.movetime_ms < 0 && !limits.infinite) {
        int64_t my_time = (pos_.stm == WHITE) ? wtime : btime;
        int64_t my_inc = (pos_.stm == WHITE) ? winc : binc;
        if (my_time >= 0) {
            int64_t divisor = (movestogo > 0) ? std::min(movestogo + 1, 40) : 25;
            int64_t soft = my_time / divisor + (my_inc * 4) / 5;
            int64_t max_safe = std::max<int64_t>(1, my_time - 30);
            soft = std::clamp<int64_t>(soft, 1, max_safe);
            int64_t hard = std::clamp<int64_t>(std::min(my_time / 4, soft * 3), 1, max_safe);
            limits.soft_limit_ms = soft;
            limits.hard_limit_ms = hard;
        }
    }

    const NNUE* active_nnue = nnue_.is_loaded() ? &nnue_ : nullptr;
    bool active_use = use_nnue_ && (active_nnue != nullptr);

    search_thread_ = std::thread([this, limits, active_nnue, active_use]() {
        SearchResult res = searcher_.search(pos_, limits, active_nnue, active_use);
        std::cout << "bestmove " << move_to_uci(res.best_move) << '\n' << std::flush;
    });
}

void UCIEngine::handle_perft(const std::string& line) {
    stop_search_thread();
    std::istringstream iss(line);
    std::string cmd;
    int depth = 1;
    iss >> cmd >> depth;
    depth = std::max(1, depth);

    auto t0 = std::chrono::steady_clock::now();
    uint64_t nodes = searcher_.perft(pos_, depth, true);
    auto t1 = std::chrono::steady_clock::now();
    double secs = std::chrono::duration<double>(t1 - t0).count();
    if (secs > 0.0001) {
        std::cout << "Perft NPS: " << static_cast<uint64_t>(nodes / secs)
                  << " (" << static_cast<int>(secs * 1000) << " ms)\n" << std::flush;
    }
}

void UCIEngine::handle_eval() {
    stop_search_thread();
    bool active_nnue = use_nnue_ && nnue_.is_loaded();
    if (active_nnue) {
        pos_.attach_nnue(&nnue_, true);
    }
    int score_cp = evaluate(pos_, active_nnue ? &nnue_ : nullptr, active_nnue);
    std::cout << "score: " << score_cp << " cp | evaluator: " << (active_nnue ? "NNUE" : "PeSTO") << '\n' << std::flush;
}

void UCIEngine::handle_legal() {
    stop_search_thread();
    MoveList list;
    generate_legal(pos_, list);
    if (list.count == 0) {
        std::cout << "none\n";
    } else {
        for (int i = 0; i < list.count; ++i) {
            if (i > 0) std::cout << ' ';
            std::cout << move_to_uci(list.moves[i]);
        }
        std::cout << '\n';
    }
    GameStatus st = pos_.game_status(list.count > 0);
    std::cout << "status: " << status_to_str(st) << '\n' << std::flush;
}

void UCIEngine::handle_nnuecheck(const std::string& line) {
    stop_search_thread();
    if (!nnue_.is_loaded()) {
        std::cout << "FAIL: no NNUE loaded\n" << std::flush;
        return;
    }
    std::istringstream iss(line);
    std::string cmd;
    int steps = 500;
    iss >> cmd >> steps;
    steps = std::clamp(steps, 1, 50000);

    pos_.attach_nnue(&nnue_, true);
    std::mt19937 rng(42);
    int checked = 0;
    int mismatches = 0;
    int played_depth = 0;
    std::vector<Move> played;
    played.reserve(steps);

    for (int s = 0; s < steps; ++s) {
        Accumulator full_acc{};
        nnue_.refresh(pos_, full_acc);
        const Accumulator& inc_acc = pos_.current_acc();

        bool acc_eq = (std::memcmp(full_acc.values, inc_acc.values, sizeof(full_acc.values)) == 0);
        int eval_inc = nnue_.evaluate(inc_acc, pos_.stm);
        int eval_full = nnue_.evaluate(full_acc, pos_.stm);
        checked++;
        if (!acc_eq || eval_inc != eval_full) {
            mismatches++;
            std::cout << "MISMATCH at step " << s << " fen=" << pos_.to_fen()
                      << " acc_eq=" << acc_eq << " inc=" << eval_inc << " full=" << eval_full << '\n';
            break;
        }

        MoveList legal;
        generate_legal(pos_, legal);
        if (legal.count == 0 || pos_.game_ply >= 250 || pos_.halfmove >= 100) {
            // Unmake half the moves or reset to startpos
            if (!played.empty()) {
                for (int k = 0; k < std::min<int>(played.size(), 10); ++k) {
                    pos_.unmake_move(played.back());
                    played.pop_back();
                }
            } else {
                pos_.set_fen(START_FEN);
            }
            continue;
        }
        std::uniform_int_distribution<int> dist(0, legal.count - 1);
        Move m = legal.moves[dist(rng)];
        pos_.make_move(m);
        played.push_back(m);
        played_depth = std::max<int>(played_depth, played.size());
    }

    // Verify unmake restores initial accumulator bit-for-bit too
    while (!played.empty()) {
        Move m = played.back();
        played.pop_back();
        pos_.unmake_move(m);
        Accumulator full_acc{};
        nnue_.refresh(pos_, full_acc);
        if (std::memcmp(full_acc.values, pos_.current_acc().values, sizeof(full_acc.values)) != 0) {
            mismatches++;
            std::cout << "UNMAKE MISMATCH fen=" << pos_.to_fen() << '\n';
            break;
        }
    }

    if (mismatches == 0) {
        std::cout << "PASS: NNUE incremental == full recompute across " << checked
                  << " positions (max depth " << played_depth << ") and full unmake\n" << std::flush;
    } else {
        std::cout << "FAIL: " << mismatches << " mismatches\n" << std::flush;
    }
}

void UCIEngine::loop() {
    std::string line;
    while (std::getline(std::cin, line)) {
        line = trim(line);
        if (line.empty()) continue;

        std::istringstream iss(line);
        std::string cmd;
        iss >> cmd;

        if (cmd == "uci") {
            handle_uci();
        } else if (cmd == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (cmd == "ucinewgame") {
            stop_search_thread();
            searcher_.clear_tt();
            searcher_.reset_heuristics();
            pos_.set_fen(START_FEN);
        } else if (cmd == "setoption") {
            handle_setoption(line);
        } else if (cmd == "position") {
            handle_position(line);
        } else if (cmd == "go") {
            handle_go(line);
        } else if (cmd == "stop") {
            stop_search_thread();
        } else if (cmd == "quit") {
            stop_search_thread();
            return;
        } else if (cmd == "perft") {
            handle_perft(line);
        } else if (cmd == "eval") {
            handle_eval();
        } else if (cmd == "d") {
            stop_search_thread();
            std::cout << pos_.ascii() << std::flush;
        } else if (cmd == "legal") {
            handle_legal();
        } else if (cmd == "nnuecheck") {
            handle_nnuecheck(line);
        }
    }

    // If stdin hit EOF while a search is running (e.g. piped test), let it finish cleanly!
    if (search_thread_.joinable()) {
        search_thread_.join();
    }
}

} // namespace chess
