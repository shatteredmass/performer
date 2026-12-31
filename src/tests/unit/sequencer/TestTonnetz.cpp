#include "UnitTest.h"

#include "apps/sequencer/model/Tonnetz.h"

#include <cstdint>
#include <cstring>
#include <initializer_list>

using Grid = Tonnetz::Grid;
using StartChord = Tonnetz::StartChord;

// Parses a move character: 'P', 'L', 'R', or anything else for no move.
static Tonnetz::Move parseMove(char c) {
    switch (c) {
    case 'P': return Tonnetz::Move::P;
    case 'L': return Tonnetz::Move::L;
    case 'R': return Tonnetz::Move::R;
    default:  return Tonnetz::Move::Last;
    }
}

// Plays one move per gate from the start chord and checks the moved note
// (semitones from the root) after each gate. No move ('N') leaves the note alone.
static void expectWalk(Grid grid, StartChord startChord, const char *moves, const int *expected, int count) {
    Tonnetz tonnetz;
    tonnetz.reset(grid, startChord);
    expectEqual(int(strlen(moves)), count, "moves and expected notes differ in length");
    for (int gate = 0; gate < count; ++gate) {
        Tonnetz::Move move = parseMove(moves[gate]);
        if (move != Tonnetz::Move::Last) {
            expectTrue(tonnetz.applyMove(move, {}), "move refused");
        }
        int note = tonnetz.movedNoteSemitones();
        if (note != expected[gate]) {
            print("gate %d: moved note %d, expected %d\n", gate + 1, note, expected[gate]);
        }
        expectEqual(note, expected[gate]);
    }
}

#define WALK(_grid_, _start_, _moves_, ...) do { \
    static const int expected[] = { __VA_ARGS__ }; \
    expectWalk(_grid_, _start_, _moves_, expected, int(sizeof(expected) / sizeof(expected[0]))); \
} while (0)

// Small deterministic generator, so random walks repeat on every platform.
struct Rng {
    uint32_t state;
    uint32_t next() {
        state = state * 1664525u + 1013904223u;
        return state >> 8;
    }
};

// Checks that the chord is a valid shape, and that every note sits on the
// pitch its grid spot gives.
static void expectValidChord(const Tonnetz &t) {
    int root = t.note(Tonnetz::Root);
    int middle = t.note(Tonnetz::Middle);
    int top = t.note(Tonnetz::Top);
    if (t.isKeyed()) {
        expectEqual(Tonnetz::floorMod(middle - root, 7), 4, "fifth is not a fifth");
        expectEqual(Tonnetz::floorMod(top - root, 7), t.isMinor() ? 5 : 6, "top is not a sixth or seventh");
    } else {
        expectEqual(Tonnetz::floorMod(middle - root, 12), t.isMinor() ? 3 : 4, "third is not a third");
        expectEqual(Tonnetz::floorMod(top - root, 12), 7, "fifth is not a fifth");
    }
    for (int role = 0; role < 3; ++role) {
        int32_t i, k;
        t.rolePosition(role, i, k);
        expectEqual(t.note(role), Tonnetz::spotNote(t.grid(), i, k), "note is off its grid spot");
    }
}

static int countSame(const Tonnetz &a, const Tonnetz &b) {
    bool used[3] = { false, false, false };
    int same = 0;
    for (int x = 0; x < 3; ++x) {
        for (int y = 0; y < 3; ++y) {
            if (!used[y] && a.note(x) == b.note(y)) {
                used[y] = true;
                ++same;
                break;
            }
        }
    }
    return same;
}

// Random walk with the edge check on: every gate either changes exactly one
// note or changes nothing.
static void randomWalk(Tonnetz &t, Rng &rng, int moves, int offset) {
    for (int n = 0; n < moves; ++n) {
        Tonnetz before = t;
        Tonnetz::Move move = Tonnetz::Move(rng.next() % 3);
        bool moved = t.applyMove(move, Tonnetz::Offset(offset));
        if (moved) {
            expectEqual(countSame(before, t), 2, "a move must keep two notes");
            expectTrue(t.isMinor() != before.isMinor(), "a move must flip the shape");
            int note = t.movedNoteSemitones() + offset;
            expectTrue(note >= -Tonnetz::EdgeSemitones && note <= Tonnetz::EdgeSemitones, "moved past the edge");
        } else {
            expectEqual(countSame(before, t), 3, "a refused move must change nothing");
            expectEqual(t.movedNoteSemitones(), before.movedNoteSemitones(), "a refused move must repeat the note");
        }
        expectValidChord(t);
    }
}

UNIT_TEST("Tonnetz") {

    // Chromatic grid

    CASE("A: major, P x 6") {
        WALK(Grid::Chromatic, StartChord::Major, "PPPPPP", 3, 4, 3, 4, 3, 4);
    }

    CASE("B: major, L x 6") {
        WALK(Grid::Chromatic, StartChord::Major, "LLLLLL", -1, 0, -1, 0, -1, 0);
    }

    CASE("C: major, P L R x 2") {
        WALK(Grid::Chromatic, StartChord::Major, "PLRPLR", 3, 8, 5, 9, 4, 7);
    }

    CASE("D: major, L P R x 2") {
        WALK(Grid::Chromatic, StartChord::Major, "LPRLPR", -1, 8, 1, 9, 0, 7);
    }

    CASE("E: major, N makes no move") {
        WALK(Grid::Chromatic, StartChord::Major, "PPNNPP", 3, 4, 4, 4, 3, 4);
    }

    CASE("F: major, P L x 3") {
        WALK(Grid::Chromatic, StartChord::Major, "PLPLPL", 3, 8, -1, 4, 7, 0);
    }

    CASE("G: major, R P R P L R") {
        WALK(Grid::Chromatic, StartChord::Major, "RPRPLR", 9, 1, 6, 10, 5, 8);
    }

    CASE("H: minor, P x 6") {
        WALK(Grid::Chromatic, StartChord::Minor, "PPPPPP", 4, 3, 4, 3, 4, 3);
    }

    CASE("I: minor, L x 6") {
        WALK(Grid::Chromatic, StartChord::Minor, "LLLLLL", 8, 7, 8, 7, 8, 7);
    }

    CASE("J: minor, P L x 3") {
        WALK(Grid::Chromatic, StartChord::Minor, "PLPLPL", 4, -1, 8, 3, 0, 7);
    }

    // Keyed grids

    CASE("K: major grid, P x 6") {
        WALK(Grid::Major, StartChord::Major, "PPPPPP", 9, 11, 9, 11, 9, 11);
    }

    CASE("L: major grid, L x 6") {
        WALK(Grid::Major, StartChord::Major, "LLLLLL", 5, 0, 5, 0, 5, 0);
    }

    CASE("M: major grid, P L R x 2") {
        WALK(Grid::Major, StartChord::Major, "PLRPLR", 9, 2, 5, 4, 11, 7);
    }

    CASE("N: phrygian grid, P x 6") {
        WALK(Grid::Phrygian, StartChord::Major, "PPPPPP", 8, 10, 8, 10, 8, 10);
    }

    CASE("O: dorian grid, L R L R L R") {
        WALK(Grid::Dorian, StartChord::Major, "LRLRLR", 5, 14, 12, 9, 19, 15);
    }

    CASE("P: minor grid, L R L R L R") {
        WALK(Grid::Minor, StartChord::Major, "LRLRLR", 5, 14, 12, 8, 19, 15);
    }

    // Extra checks

    CASE("P L R repeats from gate 7 and returns home") {
        for (Grid grid : { Grid::Chromatic, Grid::Major, Grid::Minor, Grid::Dorian, Grid::Phrygian }) {
            for (StartChord start : { StartChord::Major, StartChord::Minor }) {
                Tonnetz t;
                t.reset(grid, start);
                bool startMinor = t.isMinor();
                int first[6];
                for (int gate = 0; gate < 18; ++gate) {
                    expectTrue(t.applyMove(parseMove("PLRPLR"[gate % 6]), {}));
                    if (gate < 6) {
                        first[gate] = t.movedNoteSemitones();
                    } else {
                        expectEqual(t.movedNoteSemitones(), first[gate % 6], "walk does not repeat");
                    }
                }
                // Back at the start chord and position.
                expectEqual(int(t.i()), 0);
                expectEqual(int(t.k()), 0);
                expectEqual(t.isMinor(), startMinor);
            }
        }
    }

    CASE("start chords sit on their grid spots") {
        for (Grid grid : { Grid::Chromatic, Grid::Major, Grid::Minor, Grid::Dorian, Grid::Phrygian }) {
            for (StartChord start : { StartChord::Major, StartChord::Minor }) {
                Tonnetz t;
                t.reset(grid, start);
                expectValidChord(t);
            }
        }
    }

    CASE("first gate plays the first move, not the root") {
        WALK(Grid::Chromatic, StartChord::Major, "P", 3);
        WALK(Grid::Chromatic, StartChord::Major, "L", -1);
        WALK(Grid::Chromatic, StartChord::Major, "R", 9);
        WALK(Grid::Chromatic, StartChord::Major, "N", 0);
        WALK(Grid::Chromatic, StartChord::Minor, "P", 4);
        WALK(Grid::Chromatic, StartChord::Minor, "L", 8);
        WALK(Grid::Chromatic, StartChord::Minor, "R", -2);
        WALK(Grid::Chromatic, StartChord::Minor, "N", 0);
        WALK(Grid::Major, StartChord::Major, "P", 9);
        WALK(Grid::Major, StartChord::Major, "L", 5);
        WALK(Grid::Major, StartChord::Major, "R", 4);
        WALK(Grid::Major, StartChord::Major, "N", 0);
    }

    CASE("3000 random moves from each of the 24 chords stay valid") {
        Rng rng = { 12345 };
        for (int root = 0; root < 12; ++root) {
            for (StartChord start : { StartChord::Major, StartChord::Minor }) {
                Tonnetz t;
                t.reset(Grid::Chromatic, start);
                // The root is an offset: notes are stored relative to it.
                randomWalk(t, rng, 3000, root);
            }
        }
    }

    CASE("3000 random moves on every keyed grid and root stay valid") {
        Rng rng = { 54321 };
        for (Grid grid : { Grid::Major, Grid::Minor, Grid::Dorian, Grid::Phrygian }) {
            for (int root = 0; root < 12; ++root) {
                Tonnetz t;
                t.reset(grid, StartChord::Major);
                randomWalk(t, rng, 3000, root);
            }
        }
    }

    CASE("keyed grids only play notes of their scale") {
        static const int8_t scales[4][7] = {
            { 0, 2, 4, 5, 7, 9, 11 },
            { 0, 2, 3, 5, 7, 8, 10 },
            { 0, 2, 3, 5, 7, 9, 10 },
            { 0, 1, 3, 5, 7, 8, 10 },
        };
        Rng rng = { 777 };
        for (int s = 0; s < 4; ++s) {
            Grid grid = Grid(int(Grid::Major) + s);
            Tonnetz t;
            t.reset(grid, StartChord::Major);
            for (int n = 0; n < 3000; ++n) {
                t.applyMove(Tonnetz::Move(rng.next() % 3), {});
                int pc = Tonnetz::floorMod(t.movedNoteSemitones(), 12);
                bool inScale = false;
                for (int d = 0; d < 7; ++d) {
                    inScale |= scales[s][d] == pc;
                }
                expectTrue(inScale, "note out of key");
            }
        }
    }

    CASE("edge uses octave and transpose offset") {
        // From C major, P plays Eb (3). With the root 58 semitones up, that
        // passes +5 V and is refused; the note stays.
        Tonnetz t;
        t.reset(Grid::Chromatic, StartChord::Major);
        expectFalse(t.applyMove(Tonnetz::Move::P, Tonnetz::Offset(58)));
        expectEqual(t.movedNoteSemitones(), 0);
        // R plays A (9): refused at offset 52, allowed at 51.
        expectFalse(t.applyMove(Tonnetz::Move::R, Tonnetz::Offset(52)));
        expectTrue(t.applyMove(Tonnetz::Move::R, Tonnetz::Offset(51)));
        expectEqual(t.movedNoteSemitones(), 9);
        // L from the start plays B (-1): refused 60 below.
        t.reset(Grid::Chromatic, StartChord::Major);
        expectFalse(t.applyMove(Tonnetz::Move::L, Tonnetz::Offset(-60)));
        expectTrue(t.applyMove(Tonnetz::Move::L, Tonnetz::Offset(-59)));
    }

    CASE("fold moves the chord by the fewest whole octaves into +-5 V, onto its grid spots") {
        Rng rng = { 1234 };
        for (int g = 0; g < int(Grid::Last); ++g) {
            for (int run = 0; run < 400; ++run) {
                Tonnetz t;
                t.reset(Grid(g), StartChord(run % 2));
                for (int n = int(rng.next() % 60); n > 0; --n) {
                    t.applyMove(Tonnetz::Move(rng.next() % 3), {});
                }
                Tonnetz::Offset offset = { int(rng.next() % 301) - 150, int(rng.next() % 61) - 30 };
                Tonnetz before = t;
                bool inside = true;
                for (int role = 0; role < 3; ++role) {
                    int semitones = before.outputSemitones(role, offset);
                    inside &= semitones >= -Tonnetz::EdgeSemitones && semitones <= Tonnetz::EdgeSemitones;
                }
                int octaves = t.fold(offset);
                expectTrue(inside == (octaves == 0), "fold must move exactly when the chord is out of range");
                int lowest = 1000, highest = -1000;
                for (int role = 0; role < 3; ++role) {
                    int semitones = t.outputSemitones(role, offset);
                    expectEqual(semitones, before.outputSemitones(role, offset) + 12 * octaves, "fold must move every note by whole octaves");
                    lowest = semitones < lowest ? semitones : lowest;
                    highest = semitones > highest ? semitones : highest;
                }
                expectTrue(lowest >= -Tonnetz::EdgeSemitones && highest <= Tonnetz::EdgeSemitones, "folded chord out of range");
                // the fewest octaves: one octave less would still be out of range
                if (octaves < 0) {
                    expectTrue(highest + 12 > Tonnetz::EdgeSemitones, "folded down too far");
                } else if (octaves > 0) {
                    expectTrue(lowest - 12 < -Tonnetz::EdgeSemitones, "folded up too far");
                }
                expectEqual(t.isMinor(), before.isMinor(), "fold must keep the shape");
                expectEqual(t.movedRole(), before.movedRole(), "fold must keep the moved role");
                expectValidChord(t);
                // and it walks on from there
                if (offset.steps == 0) {
                    randomWalk(t, rng, 50, offset.semitones);
                }
            }
        }
    }

    CASE("makeOffset ranges: home octave, octaves down and up, +-5 V") {
        auto o = Tonnetz::makeOffset(Grid::Chromatic, 2, 0, 0, 1, 1);
        expectEqual(o.low, 2 - 12);
        expectEqual(o.high, 2 + 24);
        o = Tonnetz::makeOffset(Grid::Chromatic, 0, 0, 0, 0, 0);
        expectEqual(o.low, 0);
        expectEqual(o.high, 12);
        // keyed transpose (in scale steps) moves the range with the notes: 7 steps is an octave
        o = Tonnetz::makeOffset(Grid::Dorian, 0, 0, 7, 0, 0);
        expectEqual(o.low, 12);
        expectEqual(o.high, 24);
        // never past +-5 V, and an octave is left at either end
        o = Tonnetz::makeOffset(Grid::Chromatic, 0, 5, 0, 9, 9);
        expectEqual(o.high, 60);
        o = Tonnetz::makeOffset(Grid::Chromatic, 0, 6, 0, 0, 0);
        expectEqual(o.low, 48);
        expectEqual(o.high, 60);
        o = Tonnetz::makeOffset(Grid::Chromatic, 0, -7, 0, 0, 0);
        expectEqual(o.low, -60);
        expectEqual(o.high, -48);
        // no range given: the whole +-5 V
        o = Tonnetz::makeOffset(Grid::Chromatic, 0, 0, 0);
        expectEqual(o.low, -60);
        expectEqual(o.high, 60);
    }

    CASE("fold into narrow ranges: fits two octaves, else lowest note in range, never past +-5 V") {
        Rng rng = { 99 };
        for (int g = 0; g < int(Grid::Last); ++g) {
            for (int run = 0; run < 2000; ++run) {
                Tonnetz t;
                t.reset(Grid(g), StartChord(run % 2));
                for (int n = int(rng.next() % 40); n > 0; --n) {
                    t.applyMove(Tonnetz::Move(rng.next() % 3), {});
                }
                int down = int(rng.next() % 3), up = int(rng.next() % 3);
                auto offset = Tonnetz::makeOffset(Grid(g), int(rng.next() % 12), int(rng.next() % 13) - 6,
                                                  int(rng.next() % 15) - 7, down, up);
                t.fold(offset);
                int lowest = 1000, highest = -1000;
                for (int role = 0; role < 3; ++role) {
                    int semitones = t.outputSemitones(role, offset);
                    lowest = semitones < lowest ? semitones : lowest;
                    highest = semitones > highest ? semitones : highest;
                }
                expectTrue(lowest >= -Tonnetz::EdgeSemitones && highest <= Tonnetz::EdgeSemitones, "past +-5 V");
                if (offset.high - offset.low >= 24) {
                    expectTrue(lowest >= offset.low && highest <= offset.high, "chord does not fit a range of two octaves");
                } else if ((lowest < offset.low || highest > offset.high) && highest <= Tonnetz::EdgeSemitones - 12) {
                    // it doesn't fit: the lowest note goes in the range's lowest octave
                    expectTrue(lowest >= offset.low && lowest < offset.low + 12, "lowest note not in the range's lowest octave");
                }
                // folding again changes nothing
                expectEqual(t.fold(offset), 0, "fold is not stable");
                // a move that is made stays in the range
                for (int d = 0; d < 3; ++d) {
                    Tonnetz next = t;
                    bool can = next.canMove(Tonnetz::Move(d), offset);
                    expectEqual(next.applyMove(Tonnetz::Move(d), offset), can, "canMove disagrees with move");
                    if (can) {
                        int moved = next.outputSemitones(next.movedRole(), offset);
                        expectTrue(moved >= offset.low && moved <= offset.high, "moved note outside the range");
                    }
                }
            }
        }
    }

    CASE("shiftOctaves lands on the same chord an octave away on the grid") {
        for (int g = 0; g < int(Grid::Last); ++g) {
            Tonnetz t;
            t.reset(Grid(g), StartChord::Major);
            for (int octaves : { 1, -1, 3, -5 }) {
                Tonnetz s = t;
                s.shiftOctaves(octaves);
                for (int role = 0; role < 3; ++role) {
                    expectEqual(s.noteSemitones(role), t.noteSemitones(role) + 12 * octaves, "not an octave");
                }
                expectValidChord(s);
            }
        }
    }

}