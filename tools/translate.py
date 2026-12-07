"""Decode reachable cartridge instructions and generate local C++ translation."""

import argparse
import hashlib
import pathlib
import re
import sys

ROM_START = 0xF000
DIGEST = "d44f2a115393b0a6cbcd5398d62369e652f3670a9ee585883d183e740edad0f7"
OPCODES = pathlib.Path(__file__).resolve().parents[1] / "src" / "opcodes.inc"
NOTES = {
    0xF000: "Reset, clear RAM, and enter the screen/frame loop",
    0xF00F: "Frame loop, including the D3/F1 frame counter",
    0xF13E: "Handle special effects of committed moves",
    0xF1DC: "Restore five UI/search scratch bytes",
    0xF2B6: "Fill starting ranks from the piece table",
    0xF42B: "Commit pending move and derive material/castling state",
    0xF42E: "Select maximum and full-width depth nibbles",
    0xF574: "Initialize search with cartridge Black to move",
    0xF682: "Five-byte inline king-side castling candidate record",
    0xF691: "Root candidate scoring and tie order",
    0xF71C: "Check whether to extend a changing position",
    0xF7C1: "Endgame king-distance term",
    0xF821: "Pack make/undo information into board high nibbles",
    0xF8C6: "Unmake and propagate a candidate score",
    0xF9AB: "Compare against the inherited search bound",
    0xF9F5: "Decode the winning source/ordinal pair",
    0xFA30: "Search complete. Begin move-commit animation setup",
    0xFA66: "Scan backward for the next piece",
    0xFA95: "Advance the current piece's move cursor",
    0xFAD2: "Pawn-specific move cursor",
    0xFB91: "Convert a source and displacement ordinal to a target",
    0xFBB6: "Frame-dependent root score and tactical adjustments",
    0xFD33: "Move a low-nibble piece while preserving square metadata",
    0xFD4D: "Skip the remainder of a blocked sliding ray",
    0xFD65: "Capture score with byte overflow and cutoff handling",
    0xFD91: "Recompute material and castling availability",
    0xFE7D: "Find a king and detect accompanying material",
    0xFE9C: "Distance metric used by evaluation",
    0xFED5: "Signed material deltas indexed by piece nibble",
    0xFEF2: "Initial back rank",
    0xFF82: "Decimal displacement table",
    0xFFF5: "Eight cartridge variation bytes",
    0xFFFC: "RESET and BRK vectors",
}


def decode(rom, entries, stops):
    pattern = r"OP\(0x([0-9a-f]+), (\w+), (\w), (\d+)\)"
    opcodes = {
        int(code, 16): (op, mode, int(ticks))
        for code, op, mode, ticks in re.findall(pattern, OPCODES.read_text())
    }
    branches = {"BCC", "BCS", "BEQ", "BMI", "BNE", "BPL", "BVC", "BVS"}
    todo = list(entries)
    found = {}
    while todo:
        pc = todo.pop()
        if pc in found or pc in stops or not ROM_START <= pc < 0xFFFC:
            continue
        offset = pc - ROM_START
        if rom[offset] not in opcodes:
            continue
        op, mode, ticks = opcodes[rom[offset]]
        size = 1 if mode in "ia" else 3 if mode in "wXYd" else 2
        arg = int.from_bytes(rom[offset + 1:offset + size], "little")
        nxt = pc + size
        target = nxt + (arg if arg < 128 else arg - 256) if mode == "r" else arg
        found[pc] = op, mode, ticks, arg, nxt, target
        if op in branches or op == "JSR" or (op == "JMP" and mode == "w"):
            todo.append(target)
        if op not in {"JMP", "RTS", "RTI", "BRK"}:
            todo.append(nxt)
    return found


def listing(rom):
    decoded = decode(rom, {0xF000, 0xF42B}, set())
    formats = {"m": "#${:02X}", "z": "${:02X}", "x": "${:02X},X",
               "y": "${:02X},Y", "w": "${:04X}", "X": "${:04X},X",
               "Y": "${:04X},Y", "r": "${:04X}", "j": "(${:02X},X)",
               "k": "(${:02X}),Y", "d": "(${:04X})"}
    print("; NeoStella local annotated disassembly")
    print("; Static reachability includes both outcomes of conditional branches.")
    print("; Unreached bytes are summarized as data or unclassified, never guessed as code.")
    print("; ROM SHA-256", DIGEST)
    for pc in sorted(decoded.keys() | NOTES.keys()):
        if pc in NOTES:
            print(f"\n; {pc:04X}  {NOTES[pc]}")
        if pc in decoded:
            op, mode, _, arg, _, target = decoded[pc]
            operand = "A" if mode == "a" else formats.get(mode, "").format(target if mode == "r" else arg)
            print(f"{pc:04X}  {op} {operand}".rstrip())


def translate(rom):
    decoded = decode(rom, {0xF42B}, {0xFA51})
    print("// Generated from the user's local cartridge. Keep this file in the build tree.")
    for pc, (op, mode, ticks, arg, nxt, _) in sorted(decoded.items()):
        if 0xFB91 <= pc <= 0xFBB5 or 0xFD33 <= pc <= 0xFD4C or 0xFD65 <= pc <= 0xFD90:
            continue
        print(f"case 0x{pc:04x}: return translated<Op::{op}, Mode::{mode}>"
              f"(0x{arg:04x}, 0x{nxt:04x}, {ticks});")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("rom", type=pathlib.Path)
    parser.add_argument("--native", type=pathlib.Path, help="write C++ for the local build")
    args = parser.parse_args()
    rom = args.rom.read_bytes()
    if hashlib.sha256(rom).hexdigest() != DIGEST:
        sys.exit("Unsupported Video Chess ROM revision")
    if args.native is None:
        listing(rom)
    else:
        with args.native.open("w", encoding="ascii") as out:
            old_stdout = sys.stdout
            try:
                sys.stdout = out
                translate(rom)
            finally:
                sys.stdout = old_stdout


if __name__ == "__main__":
    main()
