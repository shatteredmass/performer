#include "TonnetzPainter.h"

#include "model/Types.h"

#include "core/utils/StringBuilder.h"

#include <algorithm>
#include <cmath>

// grey levels
static constexpr int ColorLines = 0x3;
static constexpr int ColorChordFill = 0x4;
static constexpr int ColorName = 0x5;
static constexpr int ColorRefused = 0x7;
static constexpr int ColorRatchet = 0x9;
static constexpr int ColorChordName = 0xd;
static constexpr int ColorBright = 0xf;
// the Trail, newest first: blocks and line segments darker with age
static constexpr int TrailColors[TonnetzTrail::Size] = { 0xa, 0x8, 0x7, 0x6, 0x5, 0x4 };

typedef WalkCamera::Spot Spot;

static bool sameSpot(Spot a, Spot b) {
    return a.i == b.i && a.k == b.k;
}

// The spot's note name: pitch class only, with sharps.
static void spotName(StringBuilder &name, const Tonnetz &walk, Spot spot, const Tonnetz::Offset &offset) {
    auto grid = walk.grid();
    int note = Tonnetz::spotNote(grid, spot.i, spot.k);
    int semitones = walk.isKeyed() ?
        Tonnetz::toSemitones(grid, note + offset.steps) + offset.semitones :
        note + offset.semitones;
    Types::printNote(name, Tonnetz::floorMod(semitones, 12));
}

static void fillTriangle(Canvas &canvas, float x0, float y0, float x1, float y1, float x2, float y2) {
    // sort by y, then fill one row at a time
    if (y1 < y0) { std::swap(x0, x1); std::swap(y0, y1); }
    if (y2 < y0) { std::swap(x0, x2); std::swap(y0, y2); }
    if (y2 < y1) { std::swap(x1, x2); std::swap(y1, y2); }
    for (int y = int(std::ceil(y0)); y <= int(std::floor(y2)); ++y) {
        auto edge = [y] (float xa, float ya, float xb, float yb) {
            return yb == ya ? xa : xa + (xb - xa) * (y - ya) / (yb - ya);
        };
        float xa = edge(x0, y0, x2, y2);
        float xb = y < y1 ? edge(x0, y0, x1, y1) : edge(x1, y1, x2, y2);
        if (xb < xa) {
            std::swap(xa, xb);
        }
        canvas.hline(int(std::ceil(xa)), y, int(std::floor(xb)) - int(std::ceil(xa)) + 1);
    }
}

// A name centred on (x, y), on a box that keeps the grid lines off it. Text in color 0 is cut
// out of the box (text drawn with color 0 leaves no mark).
static void drawName(Canvas &canvas, int x, int y, const char *name, int color, int background) {
    int w = canvas.textWidth(name) + 2;
    canvas.setColor(background);
    canvas.fillRect(x - w / 2, y - 3, w, 7);
    if (color == 0) {
        canvas.setBlendMode(BlendMode::Sub);
        canvas.setColor(0xf);
    } else {
        canvas.setColor(color);
    }
    canvas.drawText(x - w / 2 + 1, y + 2, name);
    canvas.setBlendMode(BlendMode::Set);
}

// From the edge of one name's box to the edge of the next, with a filled head.
static void drawArrow(Canvas &canvas, float x0, float y0, float x1, float y1, int color, bool thick) {
    float length = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
    if (length < 1.f) {
        return;
    }
    float ux = (x1 - x0) / length;
    float uy = (y1 - y0) / length;
    // how far along the arrow a box of half width hw and half height hh ends
    auto boxEdge = [ux, uy] (float hw, float hh) {
        return std::min(ux != 0.f ? hw / std::fabs(ux) : 99.f, uy != 0.f ? hh / std::fabs(uy) : 99.f);
    };
    float start = boxEdge(5.f, 4.f) + 1.f;
    float end = boxEdge(6.f, 5.f) + 1.f;    // the Next Note's outline is a pixel wider
    float sx = x0 + ux * start, sy = y0 + uy * start;
    float ex = x1 - ux * end, ey = y1 - uy * end;
    canvas.setColor(color);
    canvas.line(sx, sy, ex, ey);
    if (thick) {
        canvas.line(sx - uy, sy + ux, ex - uy, ey + ux);
    }
    const float headLength = 5.f;
    const float headWidth = 3.f;
    float bx = ex - ux * headLength;
    float by = ey - uy * headLength;
    fillTriangle(canvas, ex + ux, ey + uy, bx - uy * headWidth, by + ux * headWidth, bx + uy * headWidth, by - ux * headWidth);
}

void TonnetzPainter::drawWalk(Canvas &canvas, int x, int y, int w, int h, const TonnetzPreview::Result &view,
    WalkCamera &camera, const char *caption) {

    const auto &walk = view.walk;
    const auto &offset = view.offset;

    Spot current;
    walk.movedPosition(current.i, current.k);
    Spot trail[TonnetzTrail::Size];
    int trailCount = view.trail.count();
    for (int n = 0; n < trailCount; ++n) {
        trail[n] = { current.i + view.trail.di(n), current.k + view.trail.dk(n) };
    }
    Spot next[TonnetzPreview::MaxNext];
    int nextCount = view.nextCount;
    for (int n = 0; n < nextCount; ++n) {
        next[n] = { current.i + view.next[n].di, current.k + view.next[n].dk };
    }
    Spot chord[3];
    for (int role = 0; role < 3; ++role) {
        walk.rolePosition(role, chord[role].i, chord[role].k);
    }

    camera.follow(w, h, current, next, nextCount, trail, trailCount);
    auto sx = [&] (Spot spot) { return x + camera.x(spot.i, spot.k); };
    auto sy = [&] (Spot spot) { return y + camera.y(spot.k); };

    canvas.setFont(Font::Tiny);
    canvas.setBlendMode(BlendMode::Set);
    canvas.setColor(0);
    canvas.fillRect(x, y, w, h);

    // the rows and columns of spots on the panel, and one more around it
    int originX = camera.x(0, 0);
    int originY = camera.y(0);
    int kMin = Tonnetz::floorDiv(originY - h, WalkCamera::RowHeight) - 1;
    int kMax = Tonnetz::floorDiv(originY, WalkCamera::RowHeight) + 2;
    auto rowStart = [&] (int32_t k) {
        return Tonnetz::floorDiv(-originX - WalkCamera::ColumnWidth / 2 * k, WalkCamera::ColumnWidth) - 1;
    };
    auto rowEnd = [&] (int32_t k) {
        return Tonnetz::floorDiv(w - originX - WalkCamera::ColumnWidth / 2 * k, WalkCamera::ColumnWidth) + 2;
    };

    // grid lines to the right, up-right and down-right neighbours
    canvas.setColor(ColorLines);
    for (int32_t k = kMin; k <= kMax; ++k) {
        for (int32_t i = rowStart(k); i <= rowEnd(k); ++i) {
            Spot a = { i, k };
            for (Spot b : { Spot { i + 1, k }, Spot { i, k + 1 }, Spot { i + 1, k - 1 } }) {
                canvas.line(sx(a), sy(a), sx(b), sy(b));
            }
        }
    }

    canvas.setColor(ColorChordFill);
    fillTriangle(canvas, sx(chord[0]), sy(chord[0]), sx(chord[1]), sy(chord[1]), sx(chord[2]), sy(chord[2]));

    // the Trail's line through the notes played, oldest first so the newest lies on top
    for (int n = trailCount - 1; n >= 0; --n) {
        Spot newer = n == 0 ? current : trail[n - 1];
        canvas.setColor(TrailColors[n]);
        canvas.line(sx(trail[n]), sy(trail[n]), sx(newer), sy(newer));
    }

    // an arrow to each Next Note, from where the walk is at that hit: the first bright and
    // thick, the further ratchet hits thin, refused ones thin and dim
    Spot from = current;
    for (int n = 0; n < nextCount; ++n) {
        bool refused = view.next[n].refused;
        int color = refused ? ColorRefused : n == 0 ? ColorBright : ColorRatchet;
        drawArrow(canvas, sx(from), sy(from), sx(next[n]), sy(next[n]), color, n == 0 && !refused);
        if (!refused) {
            from = next[n];
        }
    }

    // a name on every spot; the current note last, on top
    for (int32_t k = kMin; k <= kMax; ++k) {
        for (int32_t i = rowStart(k); i <= rowEnd(k); ++i) {
            Spot spot = { i, k };
            if (sameSpot(spot, current)) {
                continue;
            }
            int px = sx(spot);
            int py = sy(spot);
            FixedStringBuilder<4> name;
            spotName(name, walk, spot, offset);
            int nameWidth = canvas.textWidth(name) + 2;

            bool inChord = sameSpot(spot, chord[0]) || sameSpot(spot, chord[1]) || sameSpot(spot, chord[2]);
            int background = inChord ? ColorChordFill : 0;
            int nextIndex = 0;
            while (nextIndex < nextCount && !sameSpot(spot, next[nextIndex])) {
                ++nextIndex;
            }
            nextIndex = nextIndex < nextCount ? nextIndex : -1;
            int trailIndex = 0;
            while (trailIndex < trailCount && !sameSpot(spot, trail[trailIndex])) {
                ++trailIndex;
            }
            trailIndex = trailIndex < trailCount ? trailIndex : -1;

            if (nextIndex >= 0 && view.next[nextIndex].refused) {
                // crossed out: the current note will repeat
                drawName(canvas, px, py, name, ColorRefused, background);
                int hw = nameWidth / 2 + 1;
                canvas.setColor(ColorBright);
                canvas.line(px - hw, py - 4, px + hw, py + 4);
                canvas.line(px - hw, py + 4, px + hw, py - 4);
            } else if (nextIndex >= 0) {
                drawName(canvas, px, py, name, ColorBright, background);
                if (nextIndex == 0) {
                    canvas.setColor(ColorBright);
                    canvas.drawRect(px - nameWidth / 2 - 1, py - 4, nameWidth + 2, 9);
                }
            } else if (trailIndex >= 0) {
                int shade = TrailColors[trailIndex];
                drawName(canvas, px, py, name, shade >= 7 ? 0 : shade + 5, shade);
            } else if (inChord) {
                drawName(canvas, px, py, name, ColorChordName, ColorChordFill);
            } else {
                drawName(canvas, px, py, name, ColorName, 0);
            }
        }
    }

    FixedStringBuilder<4> name;
    spotName(name, walk, current, offset);
    drawName(canvas, sx(current), sy(current), name, 0, ColorBright);

    if (caption) {
        canvas.setColor(0);
        canvas.fillRect(x, y + h - 8, canvas.textWidth(caption) + 3, 8);
        canvas.setColor(ColorBright);
        canvas.drawText(x + 2, y + h - 2, caption);
    }
}
