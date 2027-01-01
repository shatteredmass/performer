#include "ZoneBandPainter.h"

#include "core/math/Math.h"

// Band geometry: a 20 px column just left of the scrollbar (x 248-251), spanning the 40 px menu-row
// area. 40 px / 10 V = 4 px/V. The value column's text ends well to the left, so nothing is overdrawn.
static constexpr int BandX = 226;
static constexpr int BandW = 20;
static constexpr int BandTop = 12;
static constexpr int BandHeight = 40;
static constexpr float PxPerVolt = BandHeight / 10.f;

// Shades: menu-row text is drawn brighter; the band sits quietly behind it.
static constexpr int LineColor = 0x7;       // an ordinary boundary line
static constexpr int LineEditColor = 0xf;   // the boundary being edited
static constexpr int LabelColor = 0xa;      // region letters

// y for a voltage, +5 V at BandTop and -5 V at the bottom, clamped to the band.
static int yForVolts(float volts) {
    int y = BandTop + int((5.f - volts) * PxPerVolt + 0.5f);
    return clamp(y, BandTop, BandTop + BandHeight);
}

// A horizontal boundary line across the band; the edited one is 2 px and brighter.
static void drawLine(Canvas &canvas, float volts, bool edited) {
    int y = yForVolts(volts);
    canvas.setColor(edited ? LineEditColor : LineColor);
    canvas.hline(BandX, y, BandW);
    if (edited) {
        canvas.hline(BandX, y - 1 >= BandTop ? y - 1 : y + 1, BandW);
    }
}

// A region label, centered in its band, drawn only when the region is tall enough to hold it.
static void drawLabel(Canvas &canvas, float vHi, float vLo, const char *label) {
    int yHi = yForVolts(vHi);
    int yLo = yForVolts(vLo);
    if (yLo - yHi < 7) {
        return;
    }
    canvas.setColor(LabelColor);
    canvas.drawTextCentered(BandX, yHi, BandW, yLo - yHi, label);
}

void ZoneBandPainter::draw(Canvas &canvas, float bufferVolts, float splitVolts, Edit edit) {
    canvas.setBlendMode(BlendMode::Set);
    canvas.setFont(Font::Tiny);

    float buffer = clamp(bufferVolts, 0.f, 5.f);
    float split = clamp(splitVolts, -5.f, 5.f);

    bool editBuffer = edit == Edit::Buffer;
    bool editSplit = edit == Edit::Split;

    // The two buffer lines, symmetric about 0 V. When buffer is 0 they coincide at center.
    drawLine(canvas, buffer, editBuffer);
    drawLine(canvas, -buffer, editBuffer);

    // Regions, top (most positive) to bottom (most negative). R is always the top end, P the bottom;
    // L is adjacent to the buffer on the split's side, and collapses when the split is inside it.
    if (split > buffer) {
        drawLine(canvas, split, editSplit);
        drawLabel(canvas, 5.f, split, "R");
        drawLabel(canvas, split, buffer, "L");
        drawLabel(canvas, buffer, -buffer, "0");
        drawLabel(canvas, -buffer, -5.f, "P");
    } else if (split < -buffer) {
        drawLine(canvas, split, editSplit);
        drawLabel(canvas, 5.f, buffer, "R");
        drawLabel(canvas, buffer, -buffer, "0");
        drawLabel(canvas, -buffer, split, "L");
        drawLabel(canvas, split, -5.f, "P");
    } else {
        // Degenerate: the split falls inside the buffer, so there is no L band.
        drawLabel(canvas, 5.f, buffer, "R");
        drawLabel(canvas, buffer, -buffer, "0");
        drawLabel(canvas, -buffer, -5.f, "P");
    }
}
