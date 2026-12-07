# NeoStella

<img src="assets/neostella-logo.png" alt="NeoStella logo" width="160">

NeoStella exposes the chess engine in Atari’s 1979 **Video Chess** cartridge through UCI. It runs the supplied cartridge in a headless 6507 environment and includes a C++17 translation generated locally from the same ROM. Emulation is the default.

**Supply your own copy of the Atari Video Chess ROM.** NeoStella requires the matching 4 KiB cartridge dump for Original and Xtreme. Place it at `video_chess/Video Chess.bin` or choose its location with `--rom`.

## Build and run

Use CMake 3.16 or later and a C++17 compiler. Python 3 is used for local translation, disassembly, and the regression driver.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Run `build/neostella` on a single-configuration generator, or select the executable under the configuration directory on a multi-configuration generator. On Windows the executable is named `neostella.exe`.

```sh
./build/neostella --rom "video_chess/Video Chess.bin"
python tools/translate.py "video_chess/Video Chess.bin" > docs/disassembly.generated.txt
```

CMake uses `video_chess/Video Chess.bin` by default. Set `-DNEOSTELLA_ROM=/path/to/VideoChess.bin` at configure time to generate the native backend from another local path. At runtime use `--rom`, the `NEOSTELLA_ROM` environment variable, or the UCI `ROM` option. Both backends require a local copy of the matching cartridge at runtime. A build without a local ROM omits the native backend. `-DBUILD_TESTING=OFF` and an absent build-time ROM allow an emulation build without Python. The install target installs the executable only.

The supported cartridge is 4,096 bytes with SHA-256 `d44f2a115393b0a6cbcd5398d62369e652f3670a9ee585883d183e740edad0f7`. Keep the ROM and locally generated artifacts out of source distributions.

### One-click Native build on Windows x86-64

Extract the Windows release ZIP to a writable folder, double-click `Build Native.cmd`, and select your matching local ROM. The first run downloads about 200 MiB of pinned, checksum-verified LLVM-MinGW and Python tools. Later builds reuse the local tool cache. The translator runs locally and creates `neostella-native.exe` alongside the launcher.

Add the new executable to your UCI GUI and set `ROM` to the path of your cartridge dump. This executable defaults to Native and still reads data from the local ROM at runtime. Keep both files on your machine.

## UCI

| Command or option | Behavior |
| --- | --- |
| `uci`, `isready`, `ucinewgame`, `quit` | Handshake, readiness, position reset, and shutdown |
| `position startpos [moves ...]`, `position fen ... [moves ...]` | Six-field FEN and coordinate moves, including castling, en passant, and promotions |
| `setoption name Backend value Emulation` | Run the cartridge on the headless machine |
| `setoption name Backend value Native` | Run the generated C++ path when available |
| `setoption name Variant value Xtreme` | Enable NeoStella Xtreme, the 8 KiB bank-switched search extension. `Original` is the default |
| `setoption name Difficulty value 1` | Select cartridge variation 1–8. Variation 8 is the beginner preset |
| `setoption name FrameSeed value 0` | Set the injected 16-bit frame state, range 0–65535 |
| `go` | Complete one cartridge search at the selected variation |
| `go infinite` | Complete one search and hold the result until `stop` |
| `stop` | Return the completed result if available, or `bestmove 0000` if interrupted beforehand |
| Clock, move-time, node, depth, and mate limits on `go` | Explicitly map to the selected cartridge variation |
| `searchmoves`, pondering, and unknown commands | Report unsupported behavior |

Coordinate history checks piece geometry and special-move state. It accepts positions for cartridge analysis without adjudicating check or repetition. The cartridge selects king-side castling and queen promotion. External history can include queen-side castling and underpromotion. NeoStella exposes the cartridge’s chosen move, including its own legality and game-end conventions.

For diagnostics, run `neostella --probe emulation LEVEL FRAME "FEN"`. Replace `emulation` with `native` for the translated path, `verify` for lockstep with the interpreter, or `xtreme` for the bank-switched extension. The output fields are move, instruction count, modeled cycles, raw root score, raw source, raw destination, raw move ordinal, effective full-width depth, effective maximum depth, and 128 RAM bytes in hexadecimal. Raw candidate fields precede the cartridge’s terminal-move rewrite.

## NeoStella Xtreme

Xtreme runs a new 6507 routine in a second 4 KiB bank before the original cartridge search. It raises the selected variation’s full-width and maximum search depths by one, up to the cartridge's observed limits of seven and eight respectively. It uses the Emulation backend and can take longer than Original. Select `Variant` → `Xtreme` in a UCI GUI or send `setoption name Variant value Xtreme`.

The two-bank configuration is assembled in memory by NeoStella using your local ROM. Xtreme is a headless UCI mode. See the [bank-switching implementation notes](docs/reverse-engineering.md#xtreme-bank-switching) for the entry sequence and timing.

See [Reverse engineering](docs/reverse-engineering.md) and [Fidelity measurements](docs/fidelity.md).

## License

NeoStella's source and documentation are licensed under the [GNU General Public License, version 3](LICENSE) (`GPL-3.0-only`). The Atari Video Chess ROM is separate and is required as a local input.

## Non-affiliation and rights inquiries

NeoStella is an independent project. It has no affiliation with or endorsement from Atari or the rights holders of Atari Video Chess. Atari and Video Chess are referenced to identify the original console and cartridge.

Rights holders can direct inquiries to [voccccc.github.unruffled404@aleeas.com](mailto:voccccc.github.unruffled404@aleeas.com).
