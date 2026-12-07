#include "machine.hpp"

#include <fstream>
#include <stdexcept>
#include <string>

namespace neo {

Rom loadRom(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    Rom rom;
    if (!file.read(reinterpret_cast<char*>(rom.data()), rom.size()) || file.peek() != EOF)
        throw std::runtime_error("expected a 4096-byte Video Chess ROM at " + path.string());
    // FNV is a revision discriminator. The full SHA-256 is documented separately.
    std::uint64_t hash = 14695981039346656037ull;
    for (Byte byte : rom)
        hash = (hash ^ byte) * 1099511628211ull;
    if (hash != 0x6a7e2533c6573a7cull)
        throw std::runtime_error("unsupported Video Chess ROM revision");
    return rom;
}

const std::array<Instruction, 256>& instructions() {
    static const auto table = [] {
        std::array<Instruction, 256> result{};
#define OP(code, op, mode, ticks) result[code] = {Op::op, Mode::mode, ticks, #op};
#include "opcodes.inc"
#undef OP
        return result;
    }();
    return table;
}

int length(Mode mode) {
    switch (mode) {
    case Mode::i: case Mode::a: return 1;
    case Mode::w: case Mode::X: case Mode::Y: case Mode::d: return 3;
    default: return 2;
    }
}

void Machine::selectCartridgeBank(Word address) {
    if (!f8Bank0 || (address != 0x1ff8 && address != 0x1ff9)) return;
    const unsigned bank = address & 1;
    if (bank != cartridgeBank) {
        cartridgeBank = bank;
        ++bankSwitches;
    }
}

Byte Machine::read(Word address) {
    address &= 0x1fff;
    if (address & 0x1000) {
        selectCartridgeBank(address);
        const auto& bank = cartridgeBank == 1 ? rom : *f8Bank0;
        return bank[address & 0xfff];
    }
    if (!(address & 0x80)) {
        if ((address & 15) == 12 || (address & 15) == 13) return trigger;
        return 0;
    }
    if (!(address & 0x200)) return ram[address & 127];
    switch (address & 7) {
    case 0: return joystick;
    case 2: return switches;
    case 4: {
        const auto elapsed = cycles - timerStart;
        const auto span = (static_cast<unsigned>(timerValue) + 1) * timerDivider;
        if (elapsed >= span) return static_cast<Byte>(255 - (elapsed - span));
        return static_cast<Byte>(timerValue - elapsed / timerDivider);
    }
    case 5: return cycles - timerStart >= (timerValue + 1u) * timerDivider ? 0x80 : 0;
    default: return 0;
    }
}

void Machine::write(Word address, Byte value) {
    address &= 0x1fff;
    if (address & 0x1000) {
        selectCartridgeBank(address);
        return;
    }
    if (!(address & 0x80)) {
        if ((address & 63) == 2) waitSync = true;
        return;
    }
    if (!(address & 0x200)) {
        mem(address) = value;
        return;
    }
    if ((address & 0x14) == 0x14) {
        static constexpr unsigned dividers[] = {1, 8, 64, 1024};
        timerValue = value;
        timerDivider = dividers[address & 3];
        timerStart = cycles;
    }
}

Word Machine::pair(Word address) {
    const Byte low = read(address);
    return low | (read(static_cast<Word>(address + 1)) << 8);
}

void Machine::reset() {
    pc = pair(0xfffc);
    p = I | U;
    cycles = 7;
}

void Machine::set(unsigned mask, bool state) {
    if (state) p |= mask;
    else p &= ~mask;
}

Byte Machine::nz(Byte value) {
    set(Z, value == 0);
    set(N, value & 0x80);
    return value;
}

void Machine::adc(Byte value) {
    const int carry = flag(C);
    const int binary = a + value + carry;
    if (!flag(D)) {
        set(C, binary > 255);
        set(V, (~(a ^ value) & (a ^ binary) & 128) != 0);
        a = nz(static_cast<Byte>(binary));
        return;
    }
    int low = (a & 15) + (value & 15) + carry;
    if (low >= 10) low = ((low + 6) & 15) + 16;
    int result = (a & 240) + (value & 240) + low;
    set(Z, (binary & 255) == 0);
    set(N, result & 128);
    set(V, (~(a ^ value) & (a ^ result) & 128) != 0);
    if (result >= 0xa0) result += 0x60;
    set(C, result > 255);
    a = static_cast<Byte>(result);
}

void Machine::sbc(Byte value) {
    const int borrow = !flag(C);
    const int binary = a - value - borrow;
    set(C, binary >= 0);
    set(V, ((a ^ value) & (a ^ binary) & 128) != 0);
    const Byte result = nz(static_cast<Byte>(binary));
    if (!flag(D)) {
        a = result;
        return;
    }
    int low = (a & 15) - (value & 15) - borrow;
    if (low < 0) low = ((low - 6) & 15) - 16;
    int decimal = (a & 240) - (value & 240) + low;
    if (decimal < 0) decimal -= 0x60;
    a = static_cast<Byte>(decimal);
}

void Machine::compare(Byte lhs, Byte rhs) {
    set(C, lhs >= rhs);
    nz(static_cast<Byte>(lhs - rhs));
}

void Machine::push(Byte value) { write(0x100 | s--, value); }
Byte Machine::pop() { return read(0x100 | ++s); }

Word Machine::address(Mode mode, Word operand, bool& crossed) {
    const auto zeroPair = [&](Byte low) {
        const Byte lowByte = read(low);
        return static_cast<Word>(lowByte | (read(static_cast<Byte>(low + 1)) << 8));
    };
    Word base = operand, result = operand;
    switch (mode) {
    case Mode::x: return static_cast<Byte>(operand + x);
    case Mode::y: return static_cast<Byte>(operand + y);
    case Mode::j: return zeroPair(static_cast<Byte>(operand + x));
    case Mode::k: base = zeroPair(static_cast<Byte>(operand)); result = base + y; break;
    case Mode::X: result = base + x; break;
    case Mode::Y: result = base + y; break;
    case Mode::d: {
        const Byte low = read(base);
        return low | (read((base & 0xff00) | static_cast<Byte>(base + 1)) << 8);
    }
    default: break;
    }
    crossed = (result ^ base) & 0xff00;
    return result;
}

void Machine::finish(int ticks) {
    cycles += ticks;
    if (waitSync) {
        cycles += (76 - cycles % 76) % 76;
        waitSync = false;
    }
}

// The translated cases pass constants for the opcode and addressing mode.
// Inlining lets the compiler remove the generic opcode dispatch in those cases.
#if defined(_MSC_VER)
__forceinline
#elif defined(__GNUC__)
__attribute__((always_inline)) inline
#endif
void Machine::execute(Op op, Mode mode, Word operand, int ticks) {
    bool crossed = false;
    const Word addr = address(mode, operand, crossed);
    const auto value = [&] { return mode == Mode::m ? static_cast<Byte>(operand) : read(addr); };
    const auto branch = [&](bool take) {
        if (!take) return;
        const Word target = pc + (operand < 128 ? operand : static_cast<int>(operand) - 256);
        ticks += 1 + (((target ^ pc) & 0xff00) != 0);
        pc = target;
    };
    switch (op) {
    case Op::ADC: adc(value()); break;
    case Op::AND: a = nz(a & value()); break;
    case Op::BCC: branch(!flag(C)); break;
    case Op::BCS: branch(flag(C)); break;
    case Op::BEQ: branch(flag(Z)); break;
    case Op::BMI: branch(flag(N)); break;
    case Op::BNE: branch(!flag(Z)); break;
    case Op::BPL: branch(!flag(N)); break;
    case Op::BVC: branch(!flag(V)); break;
    case Op::BVS: branch(flag(V)); break;
    case Op::BIT: {
        const Byte b = value();
        set(Z, !(a & b)); set(N, b & 128); set(V, b & 64);
        break;
    }
    case Op::CLC: set(C, false); break;
    case Op::CLD: set(D, false); break;
    case Op::CLI: set(I, false); break;
    case Op::CLV: set(V, false); break;
    case Op::CMP: compare(a, value()); break;
    case Op::CPX: compare(x, value()); break;
    case Op::CPY: compare(y, value()); break;
    case Op::DEX: x = nz(x - 1); break;
    case Op::DEY: y = nz(y - 1); break;
    case Op::EOR: a = nz(a ^ value()); break;
    case Op::INX: x = nz(x + 1); break;
    case Op::INY: y = nz(y + 1); break;
    case Op::JMP: pc = addr; break;
    case Op::JSR: {
        const Word ret = pc - 1;
        push(ret >> 8); push(static_cast<Byte>(ret));
        pc = addr;
        break;
    }
    case Op::LDA: a = nz(value()); break;
    case Op::LDX: x = nz(value()); break;
    case Op::LDY: y = nz(value()); break;
    case Op::NOP: break;
    case Op::ORA: a = nz(a | value()); break;
    case Op::PHA: push(a); break;
    case Op::PHP: push(p | B | U); break;
    case Op::PLA: a = nz(pop()); break;
    case Op::PLP: p = (pop() & ~B) | U; break;
    case Op::BRK:
        ++pc; push(pc >> 8); push(static_cast<Byte>(pc)); push(p | B | U);
        set(I, true); pc = pair(0xfffe); break;
    case Op::RTI: p = (pop() & ~B) | U; [[fallthrough]];
    case Op::RTS: {
        const Byte low = pop();
        pc = low | (pop() << 8);
        if (op == Op::RTS) ++pc;
        break;
    }
    case Op::SBC: sbc(value()); break;
    case Op::SEC: set(C, true); break;
    case Op::SED: set(D, true); break;
    case Op::SEI: set(I, true); break;
    case Op::STA: write(addr, a); crossed = false; break;
    case Op::STX: write(addr, x); break;
    case Op::STY: write(addr, y); break;
    case Op::TAX: x = nz(a); break;
    case Op::TAY: y = nz(a); break;
    case Op::TSX: x = nz(s); break;
    case Op::TXA: a = nz(x); break;
    case Op::TXS: s = x; break;
    case Op::TYA: a = nz(y); break;
    case Op::ASL: case Op::LSR: case Op::ROL: case Op::ROR: case Op::INC: case Op::DEC: {
        const Byte old = mode == Mode::a ? a : value();
        const bool carry = flag(C);
        Byte result = old;
        switch (op) {
        case Op::ASL: set(C, old & 128); result = old << 1; break;
        case Op::LSR: set(C, old & 1); result = old >> 1; break;
        case Op::ROL: set(C, old & 128); result = (old << 1) | carry; break;
        case Op::ROR: set(C, old & 1); result = (old >> 1) | (carry ? 128 : 0); break;
        case Op::INC: ++result; break;
        case Op::DEC: --result; break;
        default: break;
        }
        if (mode == Mode::a) a = nz(result);
        else write(addr, nz(result));
        crossed = false;
        break;
    }
    default: throw std::runtime_error("undocumented opcode at " + std::to_string(pc - 1));
    }
    finish(ticks + crossed);
}

void Machine::step() {
    const auto instruction = instructions()[read(pc++)];
    Word operand = 0;
    if (length(instruction.mode) > 1) operand = read(pc++);
    if (length(instruction.mode) > 2) operand |= read(pc++) << 8;
    execute(instruction.op, instruction.mode, operand, instruction.cycles);
}

template<Op op, Mode mode>
unsigned Machine::translated(Word operand, Word next, int ticks) {
    pc = next;
    execute(op, mode, operand, ticks);
    return 1;
}

unsigned Machine::decodeTarget() {
    // $fb91: the move cursor indexes a packed table of decimal displacements.
    // Carry after the table-index sum flows through the binary square conversion.
    x = mem(0xd6);
    a = read(0xffe8 + x);
    set(C, false);
    adc(mem(0xd8));
    y = a;
    a = nz(mem(0xd4) & 0x38);
    adc(mem(0xd4));
    set(D, true);
    adc(read(0xff82 + y));
    set(D, false);
    x = nz(a);
    int ticks = 34; // Base timing through the sign test.
    ticks += (mem(0xd6) >= 24) + (y >= 126);
    unsigned count = 15;
    if (flag(N)) {
        ++ticks; // Taken BMI.
    } else {
        mem(0xd5) = a;
        a = nz(a & 15);
        x = a;
        adc(mem(0xd5));
        compare(x, 8);
        set(C, a & 1);
        a = nz((a >> 1) | (x >= 8 ? 128 : 0));
        x = a;
        ticks += 16;
        count += 7;
    }
    mem(0xd5) = x;
    const Byte low = pop();
    pc = static_cast<Word>((low | (pop() << 8)) + 1);
    finish(ticks + 9);
    return count;
}

unsigned Machine::transferPiece() {
    // $fd33/$fd37/$fd44: paired entry points share the destination write.
    unsigned count = 5;
    int ticks = 19;
    if (pc == 0xfd33) {
        y = nz(mem(0xd4));
        x = nz(mem(0xd5));
        count += 2;
        ticks += 6;
    }
    if (pc != 0xfd44) {
        const Word source = 0x80 + y;
        const Byte piece = read(source);
        mem(0xe9) = piece & 15;
        write(source, nz(piece & 0xf0));
        count += 5;
        ticks += 18 + 2 * (source >= 0x100);
    }
    const Byte target = static_cast<Byte>(0x80 + x);
    a = nz((read(target) & 0xf0) | mem(0xe9));
    write(target, a);
    const Byte low = pop();
    pc = static_cast<Word>((low | (pop() << 8)) + 1);
    finish(ticks);
    return count;
}

unsigned Machine::scoreCapture() {
    // $fd65/$fd81: accumulate signed material, accepting the shortcut only
    // when the current side and the combined score pass the cartridge's tests.
    unsigned count = 1; // RTS
    int ticks = 6;
    const auto charge = [&](unsigned instructions, int time) {
        count += instructions;
        ticks += time;
    };
    const auto combined = [&] {
        a = nz(read(0xfed5 + y));
        charge(1, 4 + (y >= 43));
        set(C, false);
        y = nz(mem(0xd7));
        adc(read(0xfed5 + y));
        y = a;
        charge(4, 11 + (mem(0xd7) >= 43));
        a = nz(mem(0xda));
        charge(2, 5);
        if (!a) {
            ++ticks;
            return false;
        }
        a = nz(a ^ mem(0xe3));
        charge(2, 5);
        if (!flag(N)) {
            ++ticks;
            return false;
        }
        a = nz(y);
        set(C, false);
        adc(mem(0xda));
        charge(4, 9);
        if (!a) {
            ++ticks;
            return true;
        }
        a = nz(a ^ mem(0xe3));
        charge(2, 5);
        if (flag(N)) return false;
        ++ticks;
        return true;
    };
    if (pc == 0xfd81 || !combined()) {
        const Byte side = mem(0xe3);
        set(C, side & 128);
        a = nz(y);
        charge(4, 9);
        if (flag(C)) ++ticks;
        else {
            a = nz(a ^ 255);
            adc(1);
            charge(2, 4);
        }
        a = nz(a ^ 128);
        compare(a, 0x7b);
        const bool carry = flag(C);
        set(C, a & 1);
        a = nz((a >> 1) | (carry ? 128 : 0));
        charge(3, 6);
    }
    const Byte low = pop();
    pc = static_cast<Word>((low | (pop() << 8)) + 1);
    finish(ticks);
    return count;
}

bool Machine::hasNative() {
#ifdef NEOSTELLA_NATIVE
    return true;
#else
    return false;
#endif
}

unsigned Machine::nativeStep() {
#ifdef NEOSTELLA_NATIVE
    switch (pc) {
    case 0xfb91: return decodeTarget();
    case 0xfd33: case 0xfd37: case 0xfd44: return transferPiece();
    case 0xfd65: case 0xfd81: return scoreCapture();
#include "native.generated.inc"
    default: throw std::runtime_error("untranslated cartridge address " + std::to_string(pc));
    }
#else
    throw std::runtime_error("native backend requires a local ROM at build time");
#endif
}

} // namespace neo
