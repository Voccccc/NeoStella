# Fidelity measurements

Measured against the supplied cartridge on Windows x86-64 with Clang 22.1.8 in a Release build. Run `ctest --test-dir build -C Release -V` to reproduce the suite.

| Check | Observed result |
| --- | --- |
| Emulation vs native, deterministic move agreement | **73/73 (100%)** |
| Final RAM, raw move data, score, effective depth, instruction count, modeled cycles | **73/73 exact** |
| Lockstep comparison at translated instruction and handwritten routine boundaries | **45/45 cases** |
| ROM instructions and modeled cycles across the 73 reference searches | **1,046,411,960** instructions and **2,911,180,005** cycles |
| Booted ROM driven through controller input vs direct FEN injection | **2/2** identical selected moves, PC paths, instruction counts, and modeled cycles from `$f574` to `$fa51` |

The differential corpus spans all eight cartridge variations, both sides, opening and middlegame positions, sparse endgames, and castling, en passant, promotion, mate, and stalemate fixtures. It exercises seed zero, other low-byte values, and frame-counter boundary values. Lockstep also checks registers, flags, stack pointer, PC, and peripheral timing state.

## Controller cross-check

The harness powers on the ROM and enters `e2e4` using joystick direction and trigger inputs. It delays the final trigger to acquire two observed frame seeds, then compares the entire search PC path with direct FEN injection at the same seed.

| Frame seed | ROM output | Search instructions | Modeled search cycles |
| ---: | --- | ---: | ---: |
| 288 | `e7e5` | 589,578 | 1,631,369 |
| 311 | `e7e5` | 589,490 | 1,631,237 |

The first trace diverged at the square scanner around `$fa6b`. Injection had overwritten h2’s low nibble while setting the `$b7` mode flag. It also passed a dummy move through a8, which changed that rook’s moved flag, and initially used half-move count for `$e4`. Preserving the board nibble, choosing a neutral square for the setup move, and using the cartridge turn counter restored agreement on the two controller paths. Screen scratch bytes still differ at entry, so the controller check compares the selected move and execution path.

## Evidence limits

The match rate covers the listed test corpus. The native path shares CPU arithmetic and bus primitives with emulation, and the controller path uses the same headless model. Hardware-level timing, the full UI/graphics behavior, and independent verification against a physical console remain unverified. FEN positions enter a deterministic reconstructed state. White-to-move results use the documented rank reflection and color exchange. The console cross-check covers a normal Black response to one opening move at variation 1.
