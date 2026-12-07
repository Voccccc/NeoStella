#include "chess.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace neo {
namespace {

constexpr std::string_view pieces = " kqbnrp  KQBNRP";

int square(std::string_view name) {
    if (name.size() != 2 || name[0] < 'a' || name[0] > 'h' || name[1] < '1' || name[1] > '8')
        throw std::runtime_error("invalid square");
    return ('8' - name[1]) * 8 + (name[0] - 'a');
}

std::string name(int squareIndex) {
    return {static_cast<char>('a' + (squareIndex & 7)), static_cast<char>('8' - squareIndex / 8)};
}

unsigned number(const std::string& token) {
    unsigned result = 0;
    const auto end = token.data() + token.size();
    const auto parsed = std::from_chars(token.data(), end, result);
    if (parsed.ec != std::errc{} || parsed.ptr != end) throw std::runtime_error("invalid FEN counter");
    return result;
}

unsigned rightsFor(int sq) {
    switch (sq) {
    case 0: return 8;
    case 4: return 12;
    case 7: return 4;
    case 56: return 2;
    case 60: return 3;
    case 63: return 1;
    default: return 0;
    }
}

const Rom& xtremeBank() {
    static const Rom bank = [] {
        Rom image{};
        constexpr Byte routine[] = {
            0xa5, 0xd2,       // LDA $d2  ; maximum depth
            0xc9, 0x08,       // CMP #8
            0xb0, 0x02,       // BCS maximum_set
            0xe6, 0xd2,       // INC $d2
            0xa5, 0xd9,       // maximum_set: LDA $d9  ; full-width depth
            0xc9, 0x07,       // CMP #7
            0xb0, 0x02,       // BCS width_set
            0xe6, 0xd9,       // INC $d9
            0x4c, 0xfa, 0x00  // width_set: JMP $00fa
        };
        std::copy(std::begin(routine), std::end(routine), image.begin());
        return image;
    }();
    return bank;
}

unsigned enterXtremeBank(Machine& m) {
    // Execute from RIOT RAM during each switch so fetching the next instruction
    // remains valid when the cartridge window changes banks.
    constexpr Byte trampoline[] = {
        0xad, 0xf8, 0xff, // $f4: LDA $fff8, select the extension bank
        0x4c, 0x00, 0xf0, // $f7: JMP $f000, execute the extension
        0xad, 0xf9, 0xff, // $fa: LDA $fff9, reselect the original bank
        0x4c, 0x74, 0xf5  // $fd: JMP $f574, begin cartridge search
    };
    std::array<Byte, sizeof trampoline> saved;
    auto first = m.ram.begin() + (0xf4 & 127);
    std::copy_n(first, saved.size(), saved.begin());
    std::copy(std::begin(trampoline), std::end(trampoline), first);
    const Byte a = m.a, p = m.p;
    m.f8Bank0 = &xtremeBank();
    m.pc = 0xf4;
    unsigned instructions = 0;
    while (m.pc != 0xf574 && instructions < 16) {
        m.step();
        ++instructions;
    }
    if (m.pc != 0xf574 || m.cartridgeBank != 1 || m.bankSwitches != 2)
        throw std::runtime_error("Xtreme extension failed to return to the original bank");
    std::copy(saved.begin(), saved.end(), first);
    m.a = a;
    m.p = p;
    return instructions;
}

} // namespace

Position Position::parse(std::string_view fen) {
    Position result;
    std::istringstream stream{std::string(fen)};
    std::string placement, side, rights, target, half, full, extra;
    if (!(stream >> placement >> side >> rights >> target >> half >> full) || stream >> extra)
        throw std::runtime_error("expected six FEN fields");
    int rank = 0, file = 0, kings[2]{};
    for (char ch : placement) {
        if (ch == '/' && file == 8 && rank < 7) { ++rank; file = 0; continue; }
        if (ch >= '1' && ch <= '8') file += ch - '0';
        else {
            const auto code = pieces.find(ch);
            if (code == pieces.npos || code == 0 || file >= 8)
                throw std::runtime_error("invalid FEN placement");
            if ((code & 7) == 1) ++kings[code >> 3];
            if ((code & 7) == 6 && (rank == 0 || rank == 7))
                throw std::runtime_error("FEN pawn on promotion rank");
            result.board[rank * 8 + file++] = static_cast<Byte>(code);
        }
        if (file > 8) throw std::runtime_error("overfull FEN rank");
    }
    if (rank != 7 || file != 8 || kings[0] != 1 || kings[1] != 1)
        throw std::runtime_error("FEN requires eight ranks and one king per side");
    if (side != "w" && side != "b") throw std::runtime_error("invalid FEN side");
    result.white = side == "w";
    if (rights != "-") {
        for (char ch : rights) {
            const auto index = std::string_view("KQkq").find(ch);
            if (index == std::string_view::npos || (result.castle & (1u << index)))
                throw std::runtime_error("invalid FEN castling rights");
            result.castle |= 1u << index;
        }
    }
    for (int i = 0; i < 4; ++i) {
        constexpr int corners[] = {63, 56, 7, 0};
        const bool whiteRight = i < 2;
        if ((result.castle & (1u << i)) &&
            (result.board[corners[i]] != (whiteRight ? 13 : 5) ||
             result.board[whiteRight ? 60 : 4] != (whiteRight ? 9 : 1)))
            throw std::runtime_error("FEN castling right requires its king and rook");
    }
    if (target != "-") {
        result.ep = square(target);
        const int pawn = result.ep + (result.white ? 8 : -8);
        if (result.ep / 8 != (result.white ? 2 : 5) || result.board[result.ep] ||
            result.board[pawn] != (result.white ? 6 : 14))
            throw std::runtime_error("invalid FEN en passant state");
    }
    result.halfmove = number(half);
    result.fullmove = number(full);
    if (!result.fullmove) throw std::runtime_error("FEN fullmove must be positive");
    return result;
}

void Position::play(std::string_view move) {
    if (move.size() != 4 && move.size() != 5) throw std::runtime_error("invalid history move");
    const int from = square(move.substr(0, 2)), to = square(move.substr(2, 2));
    const Byte piece = board[from], captured = board[to];
    const int color = white ? 8 : 0, kind = piece & 7;
    const int dx = (to & 7) - (from & 7), dy = to / 8 - from / 8;
    const int ax = std::abs(dx), ay = std::abs(dy);
    const bool pawn = kind == 6;
    const bool promotion = pawn && to / 8 == (white ? 0 : 7);
    if (!piece || (piece & 8) != color || (captured && (captured & 8) == color) ||
        (captured & 7) == 1 || promotion != (move.size() == 5))
        throw std::runtime_error("invalid history move " + std::string(move));
    const bool castleMove = kind == 1 && ay == 0 && ax == 2;
    const bool rankOrFile = (ax == 0) != (ay == 0);
    const bool diagonal = ax == ay && ax != 0;
    bool valid = false;
    switch (kind) {
    case 1: valid = castleMove || (from != to && ax <= 1 && ay <= 1); break;
    case 2: valid = rankOrFile || diagonal; break;
    case 3: valid = diagonal; break;
    case 4: valid = ax * ay == 2; break;
    case 5: valid = rankOrFile; break;
    case 6: {
        const int direction = white ? -1 : 1;
        if (!dx && !captured)
            valid = dy == direction || (dy == 2 * direction &&
                    from / 8 == (white ? 6 : 1) && !board[from + 8 * direction]);
        else
            valid = ax == 1 && dy == direction && (captured || to == ep);
        break;
    }
    default: break;
    }
    if (valid && (kind == 2 || kind == 3 || kind == 5)) {
        const int stride = (dx > 0) - (dx < 0) + 8 * ((dy > 0) - (dy < 0));
        for (int i = from + stride; i != to; i += stride)
            if (board[i]) { valid = false; break; }
    }
    if (!valid) throw std::runtime_error("invalid history move " + std::string(move));
    Byte placed = piece;
    if (promotion) {
        const auto index = std::string_view("qbnr").find(move[4]);
        if (index == std::string_view::npos) throw std::runtime_error("invalid promotion");
        placed = static_cast<Byte>(color + index + 2);
    }
    if (castleMove) {
        const bool kingSide = to > from;
        const int corner = (from & 56) + (kingSide ? 7 : 0);
        const int rookTarget = from + (kingSide ? 1 : -1);
        const unsigned right = (kingSide ? 1 : 2) << (white ? 0 : 2);
        if (!(castle & right) || from != (white ? 60 : 4) || board[corner] != (color | 5) ||
            board[rookTarget] || captured || (!kingSide && board[corner + 1]))
            throw std::runtime_error("invalid castling history move");
        board[rookTarget] = board[corner];
        board[corner] = 0;
    }
    if (pawn && dx && !captured && to == ep) board[to + (white ? 8 : -8)] = 0;
    board[to] = placed;
    board[from] = 0;
    castle &= ~(rightsFor(from) | rightsFor(to));
    ep = pawn && (to - from == 16 || from - to == 16) ? (from + to) / 2 : -1;
    halfmove = (pawn || captured) ? 0 : halfmove + 1;
    if (!white) ++fullmove;
    white = !white;
}

Result search(const Rom& rom, const Position& pos, Settings settings, const std::atomic<bool>* stop,
              const std::function<void(const Machine&)>& onEntry) {
    if (settings.level < 1 || settings.level > 8) throw std::runtime_error("level must be 1 through 8");
    Machine machine(rom);
    auto& m = machine;
    const auto map = [&](int sq) { return pos.white ? sq ^ 56 : sq; };
    for (int i = 0; i < 64; ++i) {
        const auto piece = pos.board[map(i)];
        m.mem(0x80 + i) = piece && pos.white ? piece ^ 8 : piece;
    }
    const unsigned rights = pos.white ? ((pos.castle >> 2) | ((pos.castle & 3) << 2)) : pos.castle;
    if (!(rights & 12)) m.mem(0x82) |= 0x40;
    if (!(rights & 3)) m.mem(0x83) |= 0x40;
    if (!(rights & 8)) m.mem(0x84) |= 0x40;
    if (!(rights & 4)) m.mem(0x85) |= 0x40;
    if (!(rights & 2)) m.mem(0x86) |= 0x40;
    if (!(rights & 1)) m.mem(0x87) |= 0x40;
    // The cartridge increments this once per computer turn, at $fa30.
    m.mem(0xe4) = static_cast<Byte>(pos.fullmove - 1u);
    bool opponentOnlyKing = true;
    for (int i = 0; i < 64; ++i)
        if ((m.mem(0x80 + i) & 15) > 9) opponentOnlyKing = false;
    // FEN omits the previous opening latch. Start it set and let $f432-$f43f
    // clear it from material. $fe7d supplies the lone-white-king V flag in play.
    m.mem(0xe2) = static_cast<Byte>(0x80 | (opponentOnlyKing ? 0x40 : 0));
    m.mem(0xea) = static_cast<Byte>(settings.level - 1);
    m.mem(0xd3) = static_cast<Byte>(settings.frame);
    m.mem(0xf1) = static_cast<Byte>(settings.frame >> 8);
    m.mem(0xf3) = 0xc0;
    m.mem(0xb7) |= 0x80;
    // $fd91 commits a pending move and updates rook/king history. A same-square
    // record away from their starting squares makes both operations neutral.
    m.mem(0xd4) = m.mem(0xd5) = m.mem(0xd9) = m.mem(0xda) = 27;
    m.pc = 0xf42b; // JSR material/castling setup, then the cartridge's level setup.
    m.push(0);
    m.push(0);
    Result result;
    bool entered = false;
    std::uint64_t nextStopPoll = 0;
    for (;;) {
        if (stop && result.instructions >= nextStopPoll) {
            if (stop->load(std::memory_order_relaxed)) return result;
            nextStopPoll = result.instructions + 1024;
        }
        if (m.pc == 0xf42e) {
            m.mem(0xe5) = pos.ep < 0 ? 0x80 : static_cast<Byte>(map(pos.ep + (pos.white ? -8 : 8)));
            // Restore the frame seed after the setup routine uses the display scratch space.
            m.mem(0xd3) = static_cast<Byte>(settings.frame);
            m.mem(0xf1) = static_cast<Byte>(settings.frame >> 8);
        }
        if (m.pc == 0xf574) {
            if (settings.xtreme && !entered)
                result.instructions += enterXtremeBank(m);
            if (onEntry) onEntry(m);
            result.maxDepth = m.mem(0xd2);
            result.fullDepth = m.mem(0xd9);
            result.searchInstructions = result.instructions;
            result.searchCycles = m.cycles;
            entered = true;
        }
        if (m.pc == 0xfa30) {
            result.source = m.mem(0xd4);
            result.destination = m.mem(0xd5);
            result.ordinal = m.mem(0xd8);
            result.score = m.mem(0xc0);
        }
        if (m.pc == 0xfa51) {
            // The cartridge replaces its candidate with a same-square move on a loss.
            if (result.source < 64 && result.destination < 64 && m.mem(0xd4) != m.mem(0xd5)) {
                const int from = map(result.source), to = map(result.destination);
                const Byte piece = pos.board[from];
                if (piece && ((piece & 8) != 0) == pos.white &&
                    (!pos.board[to] || ((pos.board[to] ^ piece) & 8))) {
                    result.move = name(from) + name(to);
                    if ((piece & 7) == 6 && to / 8 == (pos.white ? 0 : 7)) result.move += 'q';
                }
            }
            break;
        }
        if (m.pc == 0xf00f || m.pc < 0xf000 || (!entered && result.instructions > 1000000))
            throw std::runtime_error("cartridge left the expected search path");
        if (!settings.native || settings.xtreme) {
            m.step();
            if (settings.xtreme && m.cartridgeBank != 1)
                throw std::runtime_error("unexpected F8 bank change during Xtreme search");
            ++result.instructions;
            continue;
        }
        std::optional<Machine> reference;
        if (settings.verify) reference.emplace(m);
        const Word entry = m.pc;
        const unsigned consumed = m.nativeStep();
        if (reference) {
            for (unsigned i = 0; i < consumed; ++i) reference->step();
            if (m.pc != reference->pc || m.a != reference->a || m.x != reference->x ||
                m.y != reference->y || m.s != reference->s || m.p != reference->p ||
                m.cycles != reference->cycles || m.ram != reference->ram ||
                m.timerStart != reference->timerStart || m.timerValue != reference->timerValue ||
                m.timerDivider != reference->timerDivider || m.waitSync != reference->waitSync) {
                std::ostringstream error;
                error << "translation mismatch after instruction " << result.instructions
                      << " at cartridge $" << std::hex << entry << " through $" << m.pc
                      << " (expected $" << reference->pc << ")"
                      << std::dec << ", cycles " << m.cycles << '/' << reference->cycles;
                throw std::runtime_error(error.str());
            }
        }
        result.instructions += consumed;
    }
    result.state = m.ram;
    result.cycles = m.cycles;
    result.bankSwitches = m.bankSwitches;
    result.searchInstructions = result.instructions - result.searchInstructions;
    result.searchCycles = result.cycles - result.searchCycles;
    return result;
}

} // namespace neo
