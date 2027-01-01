#include "UnitTest.h"

#include "apps/sequencer/model/TonnetzTrail.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <vector>

using Grid = Tonnetz::Grid;
using StartChord = Tonnetz::StartChord;

struct Spot {
    int32_t i;
    int32_t k;
};

static Spot playedSpot(const Tonnetz &t) {
    Spot spot;
    t.rolePosition(t.movedRole(), spot.i, spot.k);
    return spot;
}

// Parses a move character: 'P', 'L', 'R', or anything else for no move.
static Tonnetz::Move parseMove(char c) {
    switch (c) {
    case 'P': return Tonnetz::Move::P;
    case 'L': return Tonnetz::Move::L;
    case 'R': return Tonnetz::Move::R;
    default:  return Tonnetz::Move::Last;
    }
}

// Makes the moves, recording each in the trail, and returns every spot played,
// the start's first. A move that is refused plays no spot; no move plays none
// and records nothing.
static std::vector<Spot> walk(Tonnetz &t, TonnetzTrail &trail, const char *moves, Tonnetz::Offset offset = {}) {
    std::vector<Spot> played = { playedSpot(t) };
    for (int n = 0; moves[n]; ++n) {
        Tonnetz before = t;
        Tonnetz::Move move = parseMove(moves[n]);
        if (move != Tonnetz::Move::Last && t.applyMove(move, offset)) {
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
            for (const char *moves : { "P", "PLN", "PLRLNP", "PPPPPPPPPP", "PLNLPLNLPLNP" }) {
                Tonnetz t;
                t.reset(Grid(g), StartChord::Major);
                TonnetzTrail trail;
                auto played = walk(t, trail, moves);
                expectTrail(t, trail, played);
            }
        }
    }

    CASE("a refused move adds nothing") {
        Tonnetz t;
        t.reset(Grid::Chromatic, StartChord::Major);
        TonnetzTrail trail;
        // a range from C to G: P moves to Eb (3), then L is refused
        Tonnetz::Offset narrow(0, 0, 0, 7);
        auto played = walk(t, trail, "PLPLPL", narrow);
        expectTrail(t, trail, played);
    }

    CASE("no move skips the Trail") {
        Tonnetz t;
        t.reset(Grid::Chromatic, StartChord::Major);
        TonnetzTrail trail;
        auto played = walk(t, trail, "PNPNNPN");
        expectTrail(t, trail, played);
        // only the three P moves join the Trail
        expectEqual(trail.count(), 3, "no-move steps must not join the Trail");

        // an all-no-move walk leaves the Trail empty
        Tonnetz u;
        u.reset(Grid::Chromatic, StartChord::Major);
        TonnetzTrail empty;
        walk(u, empty, "NNNN");
        expectEqual(empty.count(), 0, "a walk with no moves must leave the Trail empty");
    }

    CASE("moves with the chord when the walk folds by octaves") {
        for (int g = 0; g < int(Grid::Last); ++g) {
            for (int octaves : { 1, -1, 2, -3 }) {
                Tonnetz t;
                t.reset(Grid(g), StartChord::Major);
                TonnetzTrail trail;
                walk(t, trail, "PLPPNPL");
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