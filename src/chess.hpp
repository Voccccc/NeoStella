#pragma once

#include "machine.hpp"
#include <atomic>
#include <functional>
#include <string>
#include <string_view>

namespace neo {

inline constexpr auto startFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

struct Position {
    std::array<Byte, 64> board{};
    bool white{};
    unsigned castle{};
    int ep{-1};
    unsigned halfmove{}, fullmove{};
    static Position parse(std::string_view fen);
    void play(std::string_view move);
};

struct Settings {
    int level{1};
    unsigned frame{};
    bool native{};
    bool verify{};
    bool xtreme{};
};

struct Result {
    std::string move{"0000"};
    std::uint64_t instructions{}, cycles{};
    std::uint64_t searchInstructions{}, searchCycles{};
    unsigned bankSwitches{};
    Byte score{}, source{}, destination{}, ordinal{}, maxDepth{}, fullDepth{};
    std::array<Byte, 128> state{};
};

Result search(const Rom& rom, const Position& pos, Settings settings,
              const std::atomic<bool>* stop = nullptr,
              const std::function<void(const Machine&)>& onEntry = {});

} // namespace neo
