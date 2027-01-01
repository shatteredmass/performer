#pragma once

#include "core/gfx/Canvas.h"

// Draws the CV Level zone band: a vertical voltage ruler at the right edge of the Sequence page,
// shown while Move = CV and CV Read = Level. +5 V at top, -5 V at bottom (4 px/V). The buffer is
// the None region centered on 0 V; the split voltage divides the side it lands on. Reading top to
// bottom the regions are R / 0 / L / P (negative split) or R / L / 0 / P (positive split); when
// |split| <= buffer the L region collapses and only R / 0 / P show. The band carries no numbers -
// the edited menu row already shows the value - and leaves the menu rows untouched.
class ZoneBandPainter {
public:
    // Which boundary the user is currently editing, so it can be highlighted.
    enum class Edit : uint8_t {
        None,
        Buffer,
        Split,
    };

    static void draw(Canvas &canvas, float bufferVolts, float splitVolts, Edit edit = Edit::None);
};
