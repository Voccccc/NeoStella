# Video Chess cartridge notes

The addresses here refer to the supplied 4 KiB cartridge, viewed in the 6502’s `$f000–$ffff` window. The 6507 exposes only the bottom 13 address bits externally, so the ROM maps to `$1000–$1fff` on the Atari bus. The reset vector points to `$f000`. This project generates its listing and native translation from the local cartridge. The annotated address map also draws on Oscar Toledo’s original reverse engineering. [Video Chess disassembled and commented](https://nanochess.org/video_chess.html)

## Board and work RAM

| Address | Interpretation |
| --- | --- |
| `$80–$bf` | Board low nibbles in rank-major order, a8 to h1. King 1, queen 2, bishop 3, knight 4, rook 5, pawn 6, empty 0. Bit 3 marks White |
| `$80–$8c, $8d–$99, $9a–$a6, $a7–$b3` | High-nibble fields for the reversible move stack, interleaved with the board |
| `$82–$87`, bit 6 | Moved flags for Black king, White king, Black queen-side rook, Black king-side rook, White queen-side rook, White king-side rook |
| `$88–$8b`, bit 6 | Castling unavailable flags, Black queen-side and king-side followed by White queen-side and king-side |
| `$b4, $b7, $b8`, upper bits | Move-generation and search mode bits. Preserve the low-nibble piece when changing these flags |
| `$c0–$cc` | Byte scores and saved bounds, with temporary uses in other routines |
| `$d0–$d2, $d9` | Current search depth, current full-width boundary, maximum depth, configured full-width depth |
| `$d3, $f1` | Frame counter low/high |
| `$d4–$d8` | Source, destination, piece kind, captured piece, displacement ordinal |
| `$da–$dc` | Incremental material, candidate material, king-distance term during search |
| `$e0, $e1` | Best source and ordinal during search |
| `$e2` | Packed flags including opening latch (N) and lone White king mode (V) |
| `$e3` | Searching side, `$01` Black and `$ff` White |
| `$e4` | Computer-turn counter, incremented at `$fa30`. Reset and board-edit paths can also change it |
| `$e5` | Origin of a pawn’s last double move, or a negative sentinel |
| `$ea` | Zero-based variation |
| `$ef–$fb` | Saved displacement ordinals during search, sharing memory used by UI state |

The stack at `$01ff` aliases the top of RIOT RAM. The model preserves that alias even when C++ routines handle a translated subroutine. Graphics, input, and search reuse RAM heavily. The controller test identifies which differences at the search entry affect the tested instruction sequence.

## Annotated instruction landmarks

The locally generated `docs/disassembly.generated.txt` includes mnemonics, operands, and routine annotations. Generate it with the command in the README. The following excerpts describe the control flow used by NeoStella.

| PC | Instruction or sequence | Effect |
| --- | --- | --- |
| `$f42b` | `JSR $fd91` | Apply the pending move, count material, and compute castling availability |
| `$f441` | `LDA $fff5,Y` | Load variation; branch/addition logic around it applies material and game-phase adjustments |
| `$f453–$f45c` | `AND #$0f`, store, four `LSR` operations, store | Unpack maximum and full-width depth, respectively |
| `$f5df` | `JSR $fa66` | Begin descending square scan, from index 63 toward 0 |
| `$f6a1` | `JSR $fbb6` | Calculate root order/score, including frame-dependent evaluation terms |
| `$f71c–$f775` | Material-change and follow-up tests | Decide whether to extend search beyond the full-width boundary |
| `$f821–$f88e` | Pack undo fields and push the move | Retain the bytewise board and search metadata |
| `$f8c6–$f94e` | Unpack, recompute destination, restore board | Recompute the destination from the saved source and ordinal, then undo the move and material delta |
| `$f9a1–$f9c9` | Compare bounded byte scores | Apply cutoffs without widening or rescaling the score |
| `$f9cb–$f9d8` | Store improved score and root move | Root source/ordinal changes only on strict score improvement along this path |
| `$fb9a–$fba4` | `LDA $d4; AND #$38; ADC $d4; SED; ADC $ff82,Y; CLD` | Convert the packed square and add a decimal displacement, preserving NMOS flags |
| `$fd65` | Add signed material deltas and test the inherited score | Short-circuit or normalize through the ROM’s eight-bit arithmetic |
| `$fa30–$fa51` | Increment turn count, classify score, prepare move | For a root score below 3, replace the destination with the source. This maps to UCI `0000` |

Nominal variation bytes at `$fff5` are `02 12 13 23 24 34 56 00`. The high nibble is full-width depth, the low nibble the maximum depth. Material affects both. The generator uses BCD displacements and scans the move table in cartridge order. The capture table at `$fed5` uses signed deltas with piece magnitudes 3, 15, 9, 9, 27, and 66 for pawn, rook, knight, bishop, queen, and king. The ROM evaluates candidate moves with additional root and endgame terms. The search includes original cutoffs, selective extensions, automatic queen promotion, and explicit king-side castling handling.

At `$f6b5–$f6c3` the root pass breaks equal ordering scores by comparing a packed source/mode byte and then the displacement ordinal. The root score propagator updates the winning source and ordinal at `$f9cb–$f9d8` on a strict improvement. Both passes matter to the move returned when multiple candidates reach the same final score. The search also has a lone-king evaluation branch at `$f7c1` that calls the cartridge’s square-distance routine.

## Injection and timing

The UI normally reaches `$f422` with a pending human move. Injection enters at `$f42b` with the final board and a neutral same-square move away from the king and rook origins. This runs the cartridge’s material and castling setup. FEN en passant is mapped to the previous pawn’s source and restored at `$f42e`. The cartridge searches as Black. White-to-move positions are reflected across ranks and exchanged by color, with the result mapped back. The reflected result is a NeoStella convention.

For FEN, the turn counter is fullmove minus one, the opening latch begins set before ROM setup, and the lone-opponent-king flag comes from the injected board. FEN has no previous opening latch, editor state, or physical frame history. FrameSeed establishes the deterministic display-counter state directly. The search reads `$d3` for root-order variation, including the `AND #$1b` mask and other bit tests. No separate PRNG was observed on this search path. The high byte is stored at injection and also shares search scratch space.

The headless model supplies CPU instruction cycles, RIOT RAM and timer intervals, console/joystick inputs, and TIA WSYNC stalls. Most graphics and audio writes are inert. RIOT access phase and TIA scanline timing are instruction-level approximations. The search runs with the display idle and writes color/audio registers whose output the engine does not inspect. Timing assertions in this project describe modeled cycles and the inspected ROM paths.

## Native path

The generator follows direct branch/call targets from the injection entry and emits C++ with static opcodes, operands, and instruction continuations. The translated dispatcher performs no instruction-byte fetch. The displacement decoder, low-nibble board transfer, and signed capture scorer have handwritten C++ routine implementations. The remaining search, move generation, pruning, evaluation, and setup execute as instruction-level C++ translations with the original addresses, tables, and fixed-width state. ROM data reads remain intact. The translator and emulator share arithmetic and bus primitives, so comparison cannot expose a defect common to those primitives. Full graphics and peripheral behavior remain outside the reconstruction.

## Xtreme bank switching

Xtreme maps the user-supplied cartridge as bank 1 and the new extension as bank 0. F8 provides two 4 KiB banks and selects them on reads or writes at physical `$1ff8` and `$1ff9`. One extension bank is enough for the depth routine, so the mode uses 8 KiB. [Stella F8 cartridge reference](https://github.com/stella-emu/stella/blob/master/src/emucore/CartF8.hxx)

| Stage | Behavior |
| --- | --- |
| Original setup | Run the cartridge’s setup with the flat 4 KiB map. Variations 4 and 5 read their depth bytes at `$fff8` and `$fff9`, which also serve as F8 hotspots |
| Entry at `$f574` | The host enables F8 and starts a temporary RIOT RAM trampoline at `$00f4`. Its read from `$fff8` selects bank 0, then it jumps to `$f000` |
| Extension bank | Authored 6507 code increments `$d2` up to 8 and `$d9` up to 7. It returns to RIOT RAM at `$00fa` |
| Return | The trampoline reads `$fff9` to select bank 1 and jumps to `$f574`. The host restores the borrowed RAM bytes, accumulator, and flags. The original search uses the adjusted depths |

This entry sequence depends on NeoStella to overlay F8 after the original depth-table reads and to restore the trampoline’s scratch state. The configured banks are a UCI extension, and a bootable console cartridge would require a separate loader and table relocation. The extension leaves the search algorithm in bank 1 and charges its own instructions and cycles to the probe result.
