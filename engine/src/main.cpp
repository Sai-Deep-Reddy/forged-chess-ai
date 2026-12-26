#include "bitboard.h"
#include "uci.h"

#include <filesystem>
#include <iostream>

int main(int argc, char* argv[]) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    chess::init_bitboards();

    std::string exe_dir = ".";
    if (argc > 0 && argv[0]) {
        std::error_code ec;
        std::filesystem::path p(argv[0]);
        if (p.has_parent_path()) {
            exe_dir = std::filesystem::absolute(p.parent_path(), ec).string();
        } else {
            exe_dir = std::filesystem::current_path(ec).string();
        }
    }

    chess::UCIEngine engine(exe_dir);
    engine.init_from_args(argc, argv);
    engine.loop();
    return 0;
}
