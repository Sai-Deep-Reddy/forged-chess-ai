#pragma once

#include "nnue.h"
#include "position.h"
#include "search.h"

#include <string>
#include <thread>

namespace chess {

class UCIEngine {
public:
    UCIEngine(const std::string& exe_dir);
    ~UCIEngine();

    void init_from_args(int argc, char* argv[]);
    void loop();

private:
    void stop_search_thread();
    void handle_uci();
    void handle_setoption(const std::string& line);
    void handle_position(const std::string& line);
    void handle_go(const std::string& line);
    void handle_perft(const std::string& line);
    void handle_eval();
    void handle_legal();
    void handle_nnuecheck(const std::string& line);
    bool try_load_nnue(const std::string& path, bool quiet = false);
    std::string find_default_nnue() const;

    std::string exe_dir_;
    Position pos_;
    NNUE nnue_;
    Searcher searcher_;
    bool use_nnue_ = false;
    bool force_pesto_ = false;
    std::string eval_file_ = "models/nnue.bin";
    int hash_mb_ = 64;

    std::thread search_thread_;
};

} // namespace chess
