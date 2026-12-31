#include "UnitTest.h"

#include "apps/sequencer/model/TonnetzTrail.h"

#include <cstdint>
#include <vector>

using Grid = Tonnetz::Grid;
using StartChord = Tonnetz::StartChord;
using Direction = Tonnetz::Direction;

struct Spot {
    int32_t i;
    int32_t k;
};

static Spot playedSpot(const Tonnetz &t) {
    Spot spot;
    t.rolePosition(t.movedRole(), spot.i, spot.k);
    return spot;
}

static Direction parseDirection(char c) {
    return c == '+' ? Direction::Plus : c == '-' ? Direction::Minus : Direction::Back;
}

// Makes the moves, recording each in the trail, and returns every spot played, the start's root first.
static std::vector<Spot> walk(Tonnetz &t, TonnetzTrail &trail, const char *directions, Tonnetz::Offset offset = {}) {
    std::vector<Spot> played = { playedSpot(t) };
    for (int n = 0; directions[n]; ++n) {
        Tonnetz before = t;
        if (t.move(parseDirection(directions[n]), offset)) {
            played.push_back(playedSpot(t));
        }
        trail.record(before, t);
    }
    return played;
}

// The trail, as absolute spots, must be the spots played before the current one, newest first.
static void expectTrail(const Tonnetz &t, const TonnetzTrail &trail, const std::vector<Spot> &played) {
    int expectedCount = std::min(int(played.size()) - 1, TonnetzTrail::Size);
    expectEqual(trail.count(), expectedCount, "trail length");
    Spot current = playedSpot(t);
    for (int n = 0; n < trail.count(); ++n) {
        const auto &spot = played[played.size() - 2 - n];
        expectEqual(current.i + trail.di(n), spot.i, "trail spot i");
        expectEqual(current.k + trail.dk(n), spot.k, "trail spot k");
    }
}

UNIT_TEST("TonnetzTrail") {

    CASE("keeps the last 6 played spots, newest first") {
        for (int g = 0; g < int(Grid::Last); ++g) {
            for (const char *directions : { "+", "++0", "+-+0-+", "++++++++++", "+0+0-0-0+0+0+-" }) {
                Tonnetz t;
                t.reset(Grid(g), StartChord::Major);
                TonnetzTrail trail;
                auto played = walk(t, trail, directions);
                expectTrail(t, trail, played);
            }
        }
    }

    CASE("a refused move adds nothing") {
        Tonnetz t;
        t.reset(Grid::Chromatic, StartChord::Major);
        TonnetzTrail trail;
        // a range from C to G: + moves to Eb, then Ab is refused
        Tonnetz::Offset narrow(0, 0, 0, 7);
        auto played = walk(t, trail, "++++++", narrow);
        expectTrail(t, trail, played);
    }

    CASE("moves with the chord when the walk folds by octaves") {
        for (int g = 0; g < int(Grid::Last); ++g) {
            for (int octaves : { 1, -1, 2, -3 }) {
                Tonnetz t;
                t.reset(Grid(g), StartChord::Major);
                TonnetzTrail trail;
                walk(t, trail, "+-++0+-");
                Spot before = playedSpot(t);
                std::vector<int> notes;
                for (int n = 0; n < trail.count(); ++n) {
                    notes.push_back(Tonnetz::toSemitones(t.grid(), Tonnetz::spotNote(t.grid(), before.i + trail.di(n), before.k + trail.dk(n))));
                }
                t.shiftOctaves(octaves);
                Spot after = playedSpot(t);
                for (int n = 0; n < trail.count(); ++n) {
                    int note = Tonnetz::toSemitones(t.grid(), Tonnetz::spotNote(t.grid(), after.i + trail.di(n), after.k + trail.dk(n)));
                    expectEqual(note, notes[n] + 12 * octaves, "trail note did not move by the fold");
                }
            }
        }
    }

}
