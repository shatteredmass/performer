#include "UnitTest.h"

#include "apps/sequencer/model/Tonnetz.h"

#include <cstdint>
#include <cstring>
#include <initializer_list>

using Grid = Tonnetz::Grid;
using StartChord = Tonnetz::StartChord;
using Direction = Tonnetz::Direction;

static const int Refused = 1000;

static Direction parseDirection(char c) {
    switch (c) {
    case '+': return Direction::Plus;
    case '-': return Direction::Minus;
    default:  return Direction::Back;
    }
}

// Plays one direction per gate from the start chord and checks the moved
// note (semitones from the root) after each gate.
static void expectWalk(Grid grid, StartChord startChord, const char *directions, const int *expected, int count) {
    Tonnetz tonnetz;
    tonnetz.reset(grid, startChord);
    expectEqual(int(strlen(directions)), count, "directions and expected notes differ in length");
    for (int gate = 0; gate < count; ++gate) {
        bool moved = tonnetz.move(parseDirection(directions[gate]));
        expectTrue(moved, "move refused");
        int note = tonnetz.movedNoteSemitones();
        if (note != expected[gate]) {
            print("gate %d: moved note %d, expected %d\n", gate + 1, note, expected[gate]);
        }
        expectEqual(note, expected[gate]);
    }
}

#define WALK(_grid_, _start_, _dirs_, ...) do { \
    static const int expected[] = { __VA_ARGS__ }; \
    expectWalk(_grid_, _start_, _dirs_, expected, int(sizeof(expected) / sizeof(expected[0]))); \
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
        Direction direction = Direction(rng.next() % 3);
        bool moved = t.move(direction, offset);
        if (moved) {
            expectEqual(countSame(before, t), 2, "a move must keep two notes");
            expectTrue(t.isMinor() != before.isMinor(), "a move must flip the shape");
            int note = t.movedNoteSemitones() + offset;
            expectTrue(note >= -Tonnetz::EdgeSemitones && note <= Tonnetz::EdgeSemitones, "moved past the edge");
        } else {
            expectEqual(countSame(before, t), 3, "a refused move must change nothing");
            expectEqual(int(t.lastMove()), int(before.lastMove()), "a refused move must keep the last move");
            expectEqual(t.movedNoteSemitones(), before.movedNoteSemitones(), "a refused move must repeat the note");
        }
        expectValidChord(t);
    }
}

UNIT_TEST("Tonnetz") {

    // Chromatic grid

    CASE("A: major, + x 6") {
        WALK(Grid::Chromatic, StartChord::Major, "++++++", 3, 8, 5, 9, 4, 7);
    }

    CASE("B: major, - x 6") {
        WALK(Grid::Chromatic, StartChord::Major, "------", -1, 8, 1, 9, 0, 7);
    }

    CASE("C: major, 0 x 4") {
        WALK(Grid::Chromatic, StartChord::Major, "0000", 9, 7, 9, 7);
    }

    CASE("D: minor, + x 6") {
        WALK(Grid::Chromatic, StartChord::Minor, "++++++", 4, -1, 2, -2, 3, 0);
    }

    CASE("E: minor, - x 6") {
        WALK(Grid::Chromatic, StartChord::Minor, "------", 8, -1, 6, -2, 7, 0);
    }

    CASE("F: major, + - x 4") {
        WALK(Grid::Chromatic, StartChord::Major, "+-+-+-+-", 3, -2, 6, 1, -3, 4, 0, -5);
    }

    CASE("G: major, - + x 4") {
        WALK(Grid::Chromatic, StartChord::Major, "-+-+-+-+", -1, 2, 6, -3, 1, 4, -4, -1);
    }

    CASE("H: major, + + 0 0 +") {
        WALK(Grid::Chromatic, StartChord::Major, "++00+", 3, 8, 7, 8, 5);
    }

    CASE("I: minor, + - repeated, edge") {
        Tonnetz t;
        t.reset(Grid::Chromatic, StartChord::Minor);
        int firstRefused = 0;
        int notes[112];
        for (int gate = 1; gate <= 111; ++gate) {
            Direction direction = gate % 2 == 1 ? Direction::Plus : Direction::Minus;
            bool moved = t.move(direction);
            notes[gate] = moved ? t.movedNoteSemitones() : Refused;
            if (!moved && firstRefused == 0) {
                firstRefused = gate;
            }
        }
        print("first refused at gate %d\n", firstRefused);
        expectEqual(firstRefused, 107);
        static const int expected[] = { 60, 52, 57, Refused, 53, Refused, 56, Refused };
        for (int n = 0; n < 8; ++n) {
            int gate = 104 + n;
            if (notes[gate] != expected[n]) {
                print("gate %d: %d, expected %d\n", gate, notes[gate], expected[n]);
            }
            expectEqual(notes[gate], expected[n]);
        }
    }

    // Keyed grids

    CASE("J: major grid, + x 6") {
        WALK(Grid::Major, StartChord::Major, "++++++", 9, 2, 5, 4, 11, 7);
    }

    CASE("K: major grid, - x 6") {
        WALK(Grid::Major, StartChord::Major, "------", 5, 9, 2, 4, 0, 7);
    }

    CASE("L: phrygian grid, + x 6") {
        WALK(Grid::Phrygian, StartChord::Major, "++++++", 8, 1, 5, 3, 10, 7);
    }

    CASE("M: dorian grid, - x 6") {
        WALK(Grid::Dorian, StartChord::Major, "------", 5, 9, 2, 3, 0, 7);
    }

    CASE("N: minor grid, - + x 4") {
        WALK(Grid::Minor, StartChord::Major, "-+-+-+-+", 5, 14, 12, 8, 19, 15, 14, 22);
    }

    CASE("O: major grid, 0 x 4") {
        WALK(Grid::Major, StartChord::Major, "0000", 4, 7, 4, 7);
    }

    CASE("P: major grid, + + 0 0 +") {
        WALK(Grid::Major, StartChord::Major, "++00+", 9, 2, 7, 2, 5);
    }

    // Extra checks

    CASE("first gate plays the first move, not the root") {
        WALK(Grid::Chromatic, StartChord::Major, "+", 3);
        WALK(Grid::Chromatic, StartChord::Major, "-", -1);
        WALK(Grid::Chromatic, StartChord::Major, "0", 9);
        WALK(Grid::Chromatic, StartChord::Minor, "+", 4);
        WALK(Grid::Chromatic, StartChord::Minor, "-", 8);
        WALK(Grid::Chromatic, StartChord::Minor, "0", -2);
        WALK(Grid::Major, StartChord::Major, "+", 9);
        WALK(Grid::Major, StartChord::Major, "-", 5);
        WALK(Grid::Major, StartChord::Major, "0", 4);
    }

    CASE("A and B repeat from gate 7") {
        for (char dir : { '+', '-' }) {
            for (Grid grid : { Grid::Chromatic, Grid::Major, Grid::Minor, Grid::Dorian, Grid::Phrygian }) {
                Tonnetz t;
                t.reset(grid, StartChord::Major);
                int first[6];
                for (int gate = 0; gate < 18; ++gate) {
                    expectTrue(t.move(parseDirection(dir)));
                    if (gate < 6) {
                        first[gate] = t.movedNoteSemitones();
                    } else {
                        expectEqual(t.movedNoteSemitones(), first[gate % 6], "walk does not repeat");
                    }
                }
                // Back at the start chord and position.
                expectEqual(int(t.i()), 0);
                expectEqual(int(t.k()), 0);
                expectFalse(t.isMinor());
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
                t.move(Direction(rng.next() % 3));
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
        // From C major, + plays Eb (3). With the root 58 semitones up, that
        // passes +5 V and is refused; the note and last move stay.
        Tonnetz t;
        t.reset(Grid::Chromatic, StartChord::Major);
        expectFalse(t.move(Direction::Plus, 58));
        expectEqual(t.movedNoteSemitones(), 0);
        expectEqual(int(t.lastMove()), int(Tonnetz::Move::R));
        // 0 plays A (9): refused at offset 52, allowed at 51.
        expectFalse(t.move(Direction::Back, 52));
        expectTrue(t.move(Direction::Back, 51));
        expectEqual(t.movedNoteSemitones(), 9);
        // - from the start plays B (-1): refused 60 below.
        t.reset(Grid::Chromatic, StartChord::Major);
        expectFalse(t.move(Direction::Minus, -60));
        expectTrue(t.move(Direction::Minus, -59));
    }


    CASE("fold moves the chord by the fewest whole octaves into +-5 V, onto its grid spots") {
        Rng rng = { 1234 };
        for (int g = 0; g < int(Grid::Last); ++g) {
            for (int run = 0; run < 400; ++run) {
                Tonnetz t;
                t.reset(Grid(g), StartChord(run % 2));
                for (int n = int(rng.next() % 60); n > 0; --n) {
                    t.move(Direction(rng.next() % 3));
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
                expectEqual(int(t.lastMove()), int(before.lastMove()), "fold must keep the last move");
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
                    t.move(Direction(rng.next() % 3));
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
                    bool can = next.canMove(Direction(d), offset);
                    expectEqual(next.move(Direction(d), offset), can, "canMove disagrees with move");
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
