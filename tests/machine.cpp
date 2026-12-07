#include "chess.hpp"

#include <iostream>
#include <optional>
#include <stdexcept>

using namespace neo;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void silicon() {
    Rom rom{};
    Machine m(rom);
    m.a = 0x50;
    m.p = Machine::D | Machine::U;
    m.adc(0x50);
    require(m.a == 0 && m.flag(Machine::C) && !m.flag(Machine::Z) &&
            m.flag(Machine::N) && m.flag(Machine::V), "NMOS decimal ADC flags");
    m.a = 0;
    m.sbc(1);
    require(m.a == 0x99 && !m.flag(Machine::C) && m.flag(Machine::N), "decimal borrow");
    m.write(0x1ff, 0x35);
    require(m.read(0xff) == 0x35, "RAM stack mirror");
    m.cycles = 100;
    m.write(0x296, 2);
    require(m.read(0x284) == 2, "RIOT initial interval");
    m.cycles += 128;
    require(m.read(0x284) == 0, "RIOT zero interval");
    m.cycles += 65;
    require(m.read(0x284) == 0xfe && m.read(0x285) == 0x80, "RIOT underflow");
    m.cycles = 300;
    m.write(2, 0);
    m.finish(3);
    require(m.cycles == 304, "WSYNC stall");

    Rom bank0{};
    bank0[0x000] = 0x11;
    bank0[0xff8] = 0x42;
    require(m.read(0xfff8) == 0 && m.bankSwitches == 0, "flat cartridge has no hotspots");
    m.f8Bank0 = &bank0;
    require(m.read(0xfff8) == 0x42 && m.read(0xf000) == 0x11,
            "F8 read selects bank zero before returning data");
    m.write(0x1ff9, 0xff);
    require(m.read(0xf000) == 0 && m.bankSwitches == 2, "F8 write reselects bank one");
}

void xtreme(const Rom& rom) {
    auto compare = [&](const Position& pos, int level, bool capped) {
        Settings settings{level, 64};
        const auto stock = search(rom, pos, settings);
        settings.xtreme = true;
        const auto extended = search(rom, pos, settings);
        require(stock.bankSwitches == 0 && extended.bankSwitches == 2, "Xtreme round-trip bank changes");
        require(extended.maxDepth == stock.maxDepth + !capped &&
                extended.fullDepth == stock.fullDepth + !capped, "Xtreme depth adjustment");
        require(extended.instructions > stock.instructions && extended.cycles > stock.cycles,
                "Xtreme extension executed on the 6507");
        if (capped)
            require(extended.move == stock.move && extended.state == stock.state &&
                    extended.searchInstructions == stock.searchInstructions &&
                    extended.searchCycles == stock.searchCycles, "Xtreme ceiling preserves stock search");
    };
    const auto position = Position::parse("8/8/8/8/4k3/8/3q4/4K3 w - - 0 40");
    // Both 4 and 5 read nominal difficulty bytes at F8 hotspot addresses.
    compare(position, 4, false);
    compare(position, 5, false);
    compare(position, 7, true);
}

void history() {
    auto castle = Position::parse("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 22");
    castle.play("e1c1");
    castle.play("e8g8");
    require(castle.board == Position::parse("r4rk1/8/8/8/8/8/8/2KR3R w - - 2 23").board &&
            castle.white && castle.castle == 0 && castle.ep == -1 && castle.fullmove == 23,
            "castling history");
    auto passant = Position::parse("4k3/3p4/8/4P3/8/8/8/4K3 b - - 0 28");
    passant.play("d7d5");
    require(passant.ep == 19, "double pawn history");
    passant.play("e5d6");
    require(passant.board == Position::parse("4k3/8/3P4/8/8/8/8/4K3 b - - 0 29").board &&
            passant.ep == -1 && passant.halfmove == 0, "en passant history");
    auto promotion = Position::parse("4k3/P7/8/8/8/8/8/4K3 w - - 0 32");
    promotion.play("a7a8n");
    require(promotion.board[0] == 12, "underpromotion is accepted in external history");
}

void boot(const Rom& rom) {
    Machine m(rom);
    m.reset();
    require(m.pc == 0xf000, "ROM reset vector");
    unsigned instructions = 0;
    while (m.pc != 0xf00f && instructions++ < 20000) m.step();
    require(m.pc == 0xf00f && m.s == 0xff, "power-on frame entry");
    const auto starting = Position::parse(startFen);
    for (unsigned i = 0; i < 64; ++i)
        require((m.mem(0x80 + i) & 15) == starting.board[i], "power-on board mapping");
    auto nextFrame = [&] {
        m.step();
        unsigned remaining = 100000;
        while (m.pc != 0xf00f && remaining--) m.step();
        require(m.pc == 0xf00f, "idle frame loop");
    };
    nextFrame();
    nextFrame();
    require(m.mem(0xd3) == 2, "frame counter increments");
    require(m.cycles > 20000, "headless display loop advances time");
}

void controllerAgainstInjection(const Rom& rom, unsigned delay) {
    Machine m(rom);
    m.switches = 0x3f; // Normal play, with SELECT and RESET released.
    m.reset();
    for (int steps = 0; m.pc != 0xf00f && steps < 20000; ++steps) m.step();
    require(m.pc == 0xf00f, "controller test boot");
    unsigned seed = 0;
    std::uint64_t count = 0, startCount = 0, startCycles = 0;
    std::optional<Machine> controllerEntry;
    for (unsigned frame = 0; frame < 640 && m.pc != 0xfa51; ++frame) {
        // d4 -> e4 -> e3 -> e2, select, then e3 -> e4 and commit.
        m.joystick = frame == 40 ? 0x7f :
                     frame == 80 || frame == 120 ? 0xdf :
                     frame == 200 || frame == 270 ? 0xef : 0xff;
        m.trigger = frame == 160 || frame == 350 + delay ? 0 : 0x80;
        unsigned remaining = 2000000;
        do {
            if (m.pc == 0xf574) {
                seed = m.mem(0xd3) | (m.mem(0xf1) << 8);
                startCount = count;
                startCycles = m.cycles;
                controllerEntry.emplace(m);
            }
            m.step();
            ++count;
        } while (m.pc != 0xf00f && m.pc != 0xfa51 && --remaining);
        require(remaining != 0, "controller frame budget");
    }
    require(m.pc == 0xfa51 && startCount != 0, "controller move selection");
    auto position = Position::parse(startFen);
    position.play("e2e4");
    const auto injected = search(rom, position, {1, seed}, nullptr, [&](const Machine& entry) {
        Machine direct(entry);
        Machine controller(*controllerEntry);
        for (unsigned n = 0; n <= count - startCount; ++n) {
            if (direct.pc != controller.pc) {
                std::cerr << "controller and direct paths diverged after " << n << " instructions to "
                          << std::hex << controller.pc << '/' << direct.pc << std::dec << '\n';
                throw std::runtime_error("controller and direct search instruction paths differ");
            }
            if (direct.pc == 0xfa51) break;
            direct.step();
            controller.step();
        }
    });
    require(injected.source == m.mem(0xd4) && injected.destination == m.mem(0xd5) &&
            injected.ordinal == m.mem(0xe1) && injected.score == m.mem(0xc0),
            "controller and direct injection selected different moves");
    require(injected.searchInstructions == count - startCount &&
            injected.searchCycles == m.cycles - startCycles,
            "controller and direct injection used different search timing");
    std::cout << "controller seed " << seed << ", " << injected.move << ", "
              << injected.searchInstructions << " instructions, "
              << injected.searchCycles << " cycles\n";
}

int main(int argc, char** argv) {
    try {
        silicon();
        history();
        if (argc != 2 || !std::filesystem::exists(argv[1])) return 77;
        const auto rom = loadRom(argv[1]);
        boot(rom);
        controllerAgainstInjection(rom, 0);
        controllerAgainstInjection(rom, 23);
        xtreme(rom);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
