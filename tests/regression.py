"""Exercise the ROM path before comparing it with the translated backend."""

import pathlib
import subprocess
import sys

EXE, ROM = sys.argv[1:3]
if not pathlib.Path(ROM).is_file():
    print("Local Video Chess ROM required")
    sys.exit(77)

START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"
REPLY = "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1"
ENDGAME = "8/7k/8/8/3K4/8/8/8 b - - 0 40"
TACTIC = "8/8/8/8/4k3/8/3q4/4K3 w - - 0 40"
EP_WHITE = "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 30"
EP_BLACK = "4k3/8/8/8/3pP3/8/8/4K3 b - e3 0 30"
PROMOTE = "7k/8/8/8/8/8/p7/4K3 b - - 0 38"
CASTLE = "4k2r/pppppppp/8/8/8/8/PPPPPPPP/4K3 b k - 0 10"
MATE = "7k/6Q1/6K1/8/8/8/8/8 b - - 0 40"
STALEMATE = "7k/5Q2/6K1/8/8/8/8/8 b - - 0 40"
MIDDLEGAME = "r1bq1rk1/ppp2ppp/2np1n2/2b1p3/2B1P3/2NP1N2/PPP2PPP/R1BQ1RK1 b - - 2 8"


def probe(fen, level, frame, backend="emulation"):
    result = subprocess.check_output(
        [EXE, "--rom", ROM, "--probe", backend, str(level), str(frame), fen],
        text=True,
        timeout=90,
    ).split()
    assert len(result) == 10, result
    assert int(result[1]) > 0 and int(result[2]) > int(result[1]), result
    assert len(bytes.fromhex(result[9])) == 128, result
    return result


def uci():
    with subprocess.Popen([EXE, "--rom", ROM], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, text=True) as process:
        def send(command):
            process.stdin.write(command + "\n")
            process.stdin.flush()

        def until(prefix):
            while line := process.stdout.readline():
                if line.startswith(prefix):
                    return line.strip()
            raise AssertionError(f"EOF waiting for {prefix}")

        send("uci")
        transcript = []
        while line := process.stdout.readline():
            transcript.append(line)
            if line.strip() == "uciok":
                break
        assert transcript[-1].strip() == "uciok"
        assert any("default Original var Original var Xtreme" in line for line in transcript)
        send("isready")
        until("readyok")
        send("position startpos moves e2e4")
        send("go")
        assert until("bestmove ") == "bestmove " + probe(REPLY, 1, 0)[0]
        if any("var Native" in line for line in transcript):
            send("setoption name Backend value Native")
            send("setoption name FrameSeed value 64")
            send("position fen " + EP_WHITE)
            send("go wtime 1000 btime 1000")
            until("info string go limits")
            assert until("bestmove ") == "bestmove " + probe(EP_WHITE, 1, 64)[0]
        else:
            send("setoption name FrameSeed value 64")
        send("setoption name Variant value Xtreme")
        send("position fen " + TACTIC)
        send("go")
        assert until("bestmove ") == "bestmove " + probe(TACTIC, 1, 64, "xtreme")[0]
        send("setoption name Variant value Original")
        send("position startpos moves e2e5")
        until("info string invalid history move")
        send("go searchmoves e7e5")
        until("info string unsupported go argument")
        assert until("bestmove ") == "bestmove 0000"
        send("position fen " + ENDGAME)
        send("go infinite")
        send("stop")
        until("bestmove ")
        send("quit")
        assert process.wait(timeout=5) == 0


def differential():
    fixtures = []
    for level in range(1, 9):
        frame = (0, 9, 37, 64, 128, 255, 256, 65535)[level - 1]
        fixtures.extend((fen, level, frame) for fen in
                        (EP_WHITE, EP_BLACK, PROMOTE, TACTIC, MATE, STALEMATE))
    fixtures.extend((START, level, 0) for level in range(1, 9))
    fixtures.extend((CASTLE, level, 19) for level in (1, 2, 4, 8))
    fixtures.extend((MIDDLEGAME, level, 73) for level in (1, 3, 5, 8))
    fixtures.extend((REPLY, 1, frame) for frame in (0, 9, 37, 64, 128, 255, 256, 65535))
    fixtures.append((ENDGAME, 7, 41))
    totals = [0, 0]
    for fen, level, frame in fixtures:
        reference = probe(fen, level, frame)
        candidate = probe(fen, level, frame, "native")
        assert reference == candidate, (fen, level, frame, reference, candidate)
        totals[0] += int(reference[1])
        totals[1] += int(reference[2])
    lockstep = [(fen, level, frame) for fen, level, frame in fixtures
                if fen in (EP_WHITE, TACTIC, MATE, STALEMATE) or level == 1]
    for fen, level, frame in lockstep:
        probe(fen, level, frame, "verify")
    print(f"{len(fixtures)}/{len(fixtures)} exact outcomes, RAM images and timings; "
          f"{totals[0]:,} ROM instructions, {totals[1]:,} modeled cycles; "
          f"{len(lockstep)} lockstep cases")


if "--differential" in sys.argv:
    differential()
else:
    first = probe(START, 1, 0)
    assert first == probe(START, 1, 0), "repeatability"
    assert first[0] != "0000"
    assert len({probe(START, 1, frame)[0] for frame in (0, 9, 37, 64, 128, 255)}) > 1
    assert probe(MATE, 1, 0)[0] == probe(STALEMATE, 1, 0)[0] == "0000"
    assert probe(PROMOTE, 1, 64)[0].endswith("q")
    uci()
