#pragma once

#include <cstdint>

// Places the Tonnetz grid in a Walk View panel. The grid holds still while the walk moves
// across it, so the eye can follow the moving note; it jumps only when the current note or a
// Next Note (a ratchet makes several) comes near the panel's edge.
//
// Spots are (i, k) grid positions: right is i + 1, up-right is k + 1. Positions on the panel are
// in pixels from its top-left corner.
//
// No firmware dependencies.
class WalkCamera {
public:
    static constexpr int ColumnWidth = 26;
    static constexpr int RowHeight = 11;
    // how near the panel's left and right, and top and bottom, edges a note may come
    static constexpr int MarginX = 8;
    static constexpr int MarginY = 5;

    struct Spot {
        int32_t i;
        int32_t k;
    };

    // The next follow() frames afresh.
    void reset() { _framed = false; }

    // Keeps the current note and the Next Notes inside the margins. On a jump, centres on
    // the Trail, the current note and every Next Note; if they don't fit, on the current note
    // and the Next Notes alone, and the oldest Trail notes run off the edge.
    void follow(int width, int height, Spot current, const Spot *next, int nextCount, const Spot *trail, int trailCount) {
        bool near = !_framed || nearEdge(width, height, current);
        for (int n = 0; !near && n < nextCount; ++n) {
            near = nearEdge(width, height, next[n]);
        }
        if (!near) {
            return;
        }
        Box box(current);
        for (int n = 0; n < nextCount; ++n) {
            box.add(next[n]);
        }
        Box all = box;
        for (int n = 0; n < trailCount; ++n) {
            all.add(trail[n]);
        }
        bool fits = all.right - all.left <= width - 1 - 2 * MarginX && all.bottom - all.top <= height - 1 - 2 * MarginY;
        const Box &frame = fits ? all : box;
        _x = floorHalf(width - 1 - frame.left - frame.right);
        _y = floorHalf(height - 1 - frame.top - frame.bottom);
        _framed = true;
    }

    int x(int32_t i, int32_t k) const { return _x + gridX(i, k); }
    int y(int32_t k) const { return _y + gridY(k); }

private:
    // rounds down on both sides of zero, so a frame lands the same wherever it is on the grid
    static int floorHalf(int value) { return value >= 0 ? value / 2 : -((1 - value) / 2); }

    static int gridX(int32_t i, int32_t k) { return ColumnWidth * i + ColumnWidth / 2 * k; }
    static int gridY(int32_t k) { return -RowHeight * k; }

    // spots' extent in grid pixels
    struct Box {
        Box(Spot spot) : left(gridX(spot.i, spot.k)), right(left), top(gridY(spot.k)), bottom(top) {}
        void add(Spot spot) {
            int x = gridX(spot.i, spot.k);
            int y = gridY(spot.k);
            left = x < left ? x : left;
            right = x > right ? x : right;
            top = y < top ? y : top;
            bottom = y > bottom ? y : bottom;
        }
        int left, right, top, bottom;
    };

    bool nearEdge(int width, int height, Spot spot) const {
        int sx = x(spot.i, spot.k);
        int sy = y(spot.k);
        return sx < MarginX || sx > width - 1 - MarginX || sy < MarginY || sy > height - 1 - MarginY;
    }

    bool _framed = false;
    int _x = 0;
    int _y = 0;
};
