#pragma once

#include "Tonnetz.h"

#include <cstdint>

// The Trail: the last Size spots a Tonnetz walk played before the current one,
// newest first.
//
// Each spot is kept as an offset (di, dk) from the current spot, so when the
// walk folds by octaves the Trail moves with the chord.
//
// No firmware dependencies.
class TonnetzTrail {
public:
    static constexpr int Size = 6;

    void clear() { _count = 0; }

    int count() const { return _count; }

    // Offset of a spot (0 is the newest) from the current spot.
    int di(int index) const { return _spots[index].di; }
    int dk(int index) const { return _spots[index].dk; }

    // The walk went from before to after. If the note played moved to another spot,
    // the old one joins the Trail; a refused move changes nothing.
    void record(const Tonnetz &before, const Tonnetz &after) {
        int32_t i0, k0, i1, k1;
        before.movedPosition(i0, k0);
        after.movedPosition(i1, k1);
        if (i0 != i1 || k0 != k1) {
            moved(i1 - i0, k1 - k0);
        }
    }

    // What one gate or trigger does to a walk: makes the moves (only the last one plays, so only
    // it joins the Trail), then folds the chord into the offset's range. The move is recorded
    // before the fold, so the Trail moves along with the chord.
    void play(Tonnetz &walk, const Tonnetz::Direction *moves, int count, const Tonnetz::Offset &offset) {
        Tonnetz before = walk;
        for (int n = 0; n < count; ++n) {
            walk.move(moves[n], offset);
        }
        record(before, walk);
        walk.fold(offset);
    }

private:
    // The current spot moved by (di, dk): the old one joins the front, and every spot is
    // re-expressed from the new one. A move shifts the played spot by at most two rows or
    // columns, 16 for a Random move of Distance 8, so the offsets stay well inside int8_t.
    void moved(int32_t di, int32_t dk) {
        int count = _count < Size ? _count + 1 : Size;
        for (int n = count - 1; n > 0; --n) {
            _spots[n] = { int8_t(_spots[n - 1].di - di), int8_t(_spots[n - 1].dk - dk) };
        }
        _spots[0] = { int8_t(-di), int8_t(-dk) };
        _count = count;
    }

    struct Spot {
        int8_t di;
        int8_t dk;
    };

    Spot _spots[Size];
    uint8_t _count = 0;
};
