#include "chess.hpp"

#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>

namespace {

using namespace neo;

#ifdef NEOSTELLA_DEFAULT_NATIVE
constexpr bool defaultNative = true;
#else
constexpr bool defaultNative = false;
#endif

void probe(const Rom& rom, const Position& pos, Settings settings) {
    const auto result = search(rom, pos, settings);
    std::cout << result.move << ' ' << result.instructions << ' ' << result.cycles << ' '
              << +result.score << ' ' << +result.source << ' ' << +result.destination << ' '
              << +result.ordinal << ' ' << +result.fullDepth << ' ' << +result.maxDepth << ' ';
    for (Byte value : result.state) std::cout << std::hex << std::setw(2) << std::setfill('0') << +value;
    std::cout << '\n';
}

class Uci {
public:
    explicit Uci(std::filesystem::path romPath) : path(std::move(romPath)) {}
    ~Uci() { halt(); }
    void run();

private:
    std::filesystem::path path;
    Position position = Position::parse(startFen);
    Settings settings{1, 0, defaultNative};
    std::mutex output;
    std::thread worker;
    std::atomic<bool> stopped{};

    void print(const std::string& line) {
        const std::lock_guard<std::mutex> lock(output);
        std::cout << line << std::endl;
    }
    void halt() {
        stopped.store(true, std::memory_order_relaxed);
        if (worker.joinable()) worker.join();
    }
    void setOption(std::istringstream& command);
    void setPosition(std::istringstream& command);
    void go(std::istringstream& command);
};

void Uci::setOption(std::istringstream& command) {
    std::string key, option, separator, value;
    if (!(command >> key >> option >> separator) || key != "name" || separator != "value")
        throw std::runtime_error("expected setoption name OPTION value VALUE");
    std::getline(command >> std::ws, value);
    if (option == "ROM") {
        if (value.empty()) throw std::runtime_error("ROM path is empty");
        path = std::filesystem::u8path(value);
    } else if (option == "Difficulty" || option == "FrameSeed") {
        std::size_t read = 0;
        const int n = std::stoi(value, &read);
        if (read != value.size() || (option == "Difficulty" ? n < 1 || n > 8 : n < 0 || n > 65535))
            throw std::runtime_error("option out of range");
        if (option == "Difficulty") settings.level = n;
        else settings.frame = static_cast<unsigned>(n);
    } else if (option == "Backend" && value == "Emulation") {
        settings.native = false;
    } else if (option == "Backend" && value == "Native") {
        if (!Machine::hasNative()) throw std::runtime_error("native backend requires a local ROM at build time");
        settings.native = true;
    } else if (option == "Variant" && (value == "Original" || value == "Xtreme")) {
        settings.xtreme = value == "Xtreme";
    } else {
        throw std::runtime_error("unsupported option or option value");
    }
}

void Uci::setPosition(std::istringstream& command) {
    std::string token, fen;
    command >> token;
    if (token == "startpos") fen = startFen;
    else if (token == "fen") {
        for (int i = 0; i < 6; ++i) {
            if (!(command >> token)) throw std::runtime_error("incomplete FEN");
            fen += token + ' ';
        }
    } else throw std::runtime_error("expected position startpos or position fen");
    auto next = Position::parse(fen);
    if (command >> token) {
        if (token != "moves") throw std::runtime_error("expected moves after position");
        while (command >> token) next.play(token);
    }
    position = next;
}

void Uci::go(std::istringstream& command) {
    halt();
    std::string token;
    bool waitForStop = false, mapped = false;
    while (command >> token) {
        if (token == "infinite") { waitForStop = true; continue; }
        if (token == "wtime" || token == "btime" || token == "winc" || token == "binc" ||
            token == "movestogo" || token == "movetime" || token == "depth" ||
            token == "nodes" || token == "mate") {
            long long ignored;
            if (!(command >> ignored) || ignored < 0) {
                print("info string invalid go limit");
                print("bestmove 0000");
                return;
            }
            mapped = true;
            continue;
        }
        print("info string unsupported go argument " + token);
        print("bestmove 0000");
        return;
    }
    if (mapped) print("info string go limits map to the selected cartridge difficulty");
    if (settings.xtreme && settings.native)
        print("info string Xtreme uses Emulation for F8 bank switching");
    stopped.store(false, std::memory_order_relaxed);
    worker = std::thread([this, romPath = path, pos = position, options = settings, waitForStop] {
        try {
            const auto rom = loadRom(romPath);
            const auto result = search(rom, pos, options, &stopped);
            if (waitForStop) {
                while (!stopped.load(std::memory_order_relaxed))
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            print("bestmove " + result.move);
        } catch (const std::exception& error) {
            print(std::string("info string ") + error.what());
            print("bestmove 0000");
        }
    });
}

void Uci::run() {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream input(line);
        std::string key;
        input >> key;
        try {
            if (key == "uci") {
                print("id name NeoStella");
                print("id author NeoStella contributors");
                print(std::string("option name Backend type combo default ") +
                      (defaultNative ? "Native" : "Emulation") + " var Emulation" +
                      (Machine::hasNative() ? " var Native" : ""));
                print("option name Variant type combo default Original var Original var Xtreme");
                print("option name Difficulty type spin default 1 min 1 max 8");
                print("option name FrameSeed type spin default 0 min 0 max 65535");
                print("option name ROM type string default " + path.u8string());
                print("uciok");
            } else if (key == "isready") print("readyok");
            else if (key == "position") setPosition(input);
            else if (key == "setoption") setOption(input);
            else if (key == "go") go(input);
            else if (key == "stop") halt();
            else if (key == "ucinewgame") { halt(); position = Position::parse(startFen); }
            else if (key == "quit") { halt(); return; }
            else if (key == "debug") print("info string use --probe for cartridge diagnostics");
            else if (key == "ponderhit") print("info string pondering is unsupported");
            else if (!key.empty()) print("info string unsupported command " + key);
        } catch (const std::exception& error) {
            print(std::string("info string ") + error.what());
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    try {
        std::filesystem::path romPath = "video_chess/Video Chess.bin";
        if (const char* env = std::getenv("NEOSTELLA_ROM")) romPath = std::filesystem::u8path(env);
        int i = 1;
        if (i + 1 < argc && std::string_view(argv[i]) == "--rom")
            romPath = std::filesystem::u8path(argv[++i]), ++i;
        if (i == argc) {
            Uci(romPath).run();
            return 0;
        }
        if (std::string_view(argv[i]) == "--probe" && argc - i == 5) {
            Settings settings;
            settings.level = std::stoi(argv[i + 2]);
            const int frame = std::stoi(argv[i + 3]);
            if (frame < 0 || frame > 65535) throw std::runtime_error("frame seed out of range");
            settings.frame = static_cast<unsigned>(frame);
            const std::string_view backend = argv[i + 1];
            if (backend != "emulation" && backend != "native" && backend != "verify" && backend != "xtreme")
                throw std::runtime_error("unknown probe mode");
            settings.native = backend == "native" || backend == "verify";
            settings.verify = backend == "verify";
            settings.xtreme = backend == "xtreme";
            probe(loadRom(romPath), Position::parse(argv[i + 4]), settings);
            return 0;
        }
        throw std::runtime_error("usage: neostella [--rom PATH] [--probe emulation|native|verify|xtreme LEVEL FRAME FEN]");
    } catch (const std::exception& error) {
        std::cerr << "NeoStella: " << error.what() << '\n';
        return 1;
    }
}
