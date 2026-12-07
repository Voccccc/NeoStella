#pragma once

#include <array>
#include <cstdint>
#include <filesystem>

namespace neo {

using Byte = std::uint8_t;
using Word = std::uint16_t;
using Rom = std::array<Byte, 4096>;
Rom loadRom(const std::filesystem::path& path);

enum class Op {
    invalid, ADC, AND, ASL, BCC, BCS, BEQ, BIT, BMI, BNE, BPL, BRK, BVC, BVS,
    CLC, CLD, CLI, CLV, CMP, CPX, CPY, DEC, DEX, DEY, EOR, INC, INX, INY,
    JMP, JSR, LDA, LDX, LDY, LSR, NOP, ORA, PHA, PHP, PLA, PLP, ROL, ROR,
    RTI, RTS, SBC, SEC, SED, SEI, STA, STX, STY, TAX, TAY, TSX, TXA, TXS, TYA
};
enum class Mode { i, a, m, z, x, y, w, X, Y, j, k, d, r };
struct Instruction { Op op{}; Mode mode{}; int cycles{}; const char* name{"?"}; };
const std::array<Instruction, 256>& instructions();
int length(Mode mode);

struct Machine {
    explicit Machine(const Rom& cartridge) : rom(cartridge) {}
    const Rom& rom;
    std::array<Byte, 128> ram{};
    Byte a{}, x{}, y{}, s{0xff}, p{0x24};
    Word pc{};
    std::uint64_t cycles{};
    Byte switches{0xff}, joystick{0xff}, trigger{0x80};
    Byte timerValue{};
    unsigned timerDivider{1};
    std::uint64_t timerStart{};
    bool waitSync{};
    const Rom* f8Bank0{};
    unsigned cartridgeBank{1};
    unsigned bankSwitches{};

    Byte& mem(unsigned address) { return ram[address & 127]; }
    Byte read(Word address);
    void write(Word address, Byte value);
    Word pair(Word address);
    void reset();
    void step();
    template<Op op, Mode mode> unsigned translated(Word operand, Word next, int ticks);
    unsigned nativeStep();
    unsigned decodeTarget();
    unsigned transferPiece();
    unsigned scoreCapture();
    static bool hasNative();

    enum Flag { C=1, Z=2, I=4, D=8, B=16, U=32, V=64, N=128 };
    bool flag(unsigned mask) const { return (p & mask) != 0; }
    void set(unsigned mask, bool state);
    Byte nz(Byte value);
    void adc(Byte value);
    void sbc(Byte value);
    void compare(Byte lhs, Byte rhs);
    void push(Byte value);
    Byte pop();
    Word address(Mode mode, Word operand, bool& crossed);
    void selectCartridgeBank(Word address);
    void finish(int ticks);
    void execute(Op op, Mode mode, Word operand, int ticks);
};

} // namespace neo
