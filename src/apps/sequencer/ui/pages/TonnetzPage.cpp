#include "TonnetzPage.h"

#include "engine/NoteTrackEngine.h"

#include "ui/painters/WindowPainter.h"

#include "core/utils/StringBuilder.h"

// Screen areas: header rows 0 to 8, grid columns 0 to 177, notes and plot columns 180 to 255.
static constexpr int GridRight = 177;
static constexpr int GridCenterX = 89;
static constexpr int GridCenterY = 36;
static constexpr int GridTop = 9;
static constexpr int PanelX = 180;
static constexpr int PlotTop = 22;
static constexpr int PlotBottom = 63;

// grey levels
static constexpr int ColorLines = 0x3;
static constexpr int ColorFill = 0x5;
static constexpr int ColorNote = 0x7;
static constexpr int ColorPath = 0xb;
static constexpr int ColorChord = 0xf;

// Right is i + 1, up-right is k + 1.
static float screenX(float i, float k) { return 26.f * i + 13.f * k; }
static float screenY(float k) { return -11.f * k; }

// The middle of the chord's triangle: a major (or seventh) shape covers (i, k), (i + 1, k) and
// (i, k + 1); a minor (or sixth) shape covers (i, k), (i + 1, k) and (i + 1, k - 1).
static void chordCenter(int32_t i, int32_t k, bool minor, float &ci, float &ck) {
    ci = i + (minor ? 2.f : 1.f) / 3.f;
    ck = k + (minor ? -1.f : 1.f) / 3.f;
}

// Text, or dark text on a bright box (the way WindowPainter inverts text).
static void drawLabel(Canvas &canvas, int x, int y, const char *text, int color, bool inverted) {
    canvas.setBlendMode(BlendMode::Set);
    if (inverted) {
        canvas.setColor(0xf);
        canvas.fillRect(x - 1, y - 5, canvas.textWidth(text) + 2, 7);
        canvas.setBlendMode(BlendMode::Sub);
    }
    canvas.setColor(inverted ? 0xf : color);
    canvas.drawText(x, y, text);
    canvas.setBlendMode(BlendMode::Set);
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

TonnetzPage::TonnetzPage(PageManager &manager, PageContext &context) :
    BasePage(manager, context)
{}

void TonnetzPage::enter() {
    _trackIndex = -1;
}

void TonnetzPage::updateLeds(Leds &leds) {
}

void TonnetzPage::follow(const NoteTrackEngine &trackEngine) {
    const auto &walk = trackEngine.tonnetz();
    bool fresh = _trackIndex != _project.selectedTrackIndex() || _sequence != &trackEngine.sequence() ||
        _restartCount != trackEngine.tonnetzRestartCount();
    if (fresh) {
        _trackIndex = _project.selectedTrackIndex();
        _sequence = &trackEngine.sequence();
        _restartCount = trackEngine.tonnetzRestartCount();
        _historyCount = 0;
    } else if (_moveCount == trackEngine.tonnetzMoveCount()) {
        return;
    }
    _moveCount = trackEngine.tonnetzMoveCount();

    if (_historyCount == HistorySize) {
        for (int n = 1; n < HistorySize; ++n) {
            _history[n - 1] = _history[n];
        }
        --_historyCount;
    }
    _history[_historyCount++] = {
        walk.i(), walk.k(), walk.isMinor(),
        int8_t(walk.outputSemitones(walk.movedRole(), trackEngine.tonnetzOffset()))
    };
}

void TonnetzPage::draw(Canvas &canvas) {
    WindowPainter::clear(canvas);
    canvas.setFont(Font::Tiny);
    canvas.setBlendMode(BlendMode::Set);

    const char *message = nullptr;
    const NoteTrackEngine *trackEngine = nullptr;
    if (_project.selectedTrack().trackMode() != Track::TrackMode::Note) {
        message = "NOT A NOTE TRACK";
    } else {
        trackEngine = &_engine.selectedTrackEngine().as<NoteTrackEngine>();
        if (!trackEngine->sequence().isTonnetz()) {
            message = "THE SEQUENCE IS NOT IN TONNETZ MODE";
        }
    }

    if (message) {
        _trackIndex = -1;
        WindowPainter::drawHeader(canvas, _model, _engine, "TONNETZ");
        canvas.setColor(ColorChord);
        canvas.drawTextCentered(0, 24, 256, 16, message);
        return;
    }

    follow(*trackEngine);
    drawGrid(canvas, *trackEngine);

    // the grid may run under the header and the panel: clear them before drawing on top
    canvas.setColor(0);
    canvas.fillRect(0, 0, 256, GridTop);
    canvas.fillRect(GridRight + 1, GridTop, 256 - GridRight - 1, 64 - GridTop);
    WindowPainter::drawHeader(canvas, _model, _engine, "TONNETZ");

    drawNotes(canvas, *trackEngine);
}

void TonnetzPage::drawGrid(Canvas &canvas, const NoteTrackEngine &trackEngine) {
    const auto &walk = trackEngine.tonnetz();
    auto offset = trackEngine.tonnetzOffset();
    auto grid = walk.grid();

    // keep the current chord in the middle
    float ci, ck;
    chordCenter(walk.i(), walk.k(), walk.isMinor(), ci, ck);
    float ox = GridCenterX - screenX(ci, ck);
    float oy = GridCenterY - screenY(ck);
    auto sx = [&] (float i, float k) { return ox + screenX(i, k); };
    auto sy = [&] (float k) { return oy + screenY(k); };

    int32_t i0 = walk.i();
    int32_t k0 = walk.k();
    const int Rows = 3;
    const int Columns = 6;

    // grid lines to the right, up-right and down-right neighbours
    canvas.setColor(ColorLines);
    for (int32_t k = k0 - Rows; k <= k0 + Rows; ++k) {
        for (int32_t i = i0 - Columns - Rows; i <= i0 + Columns + Rows; ++i) {
            canvas.line(sx(i, k), sy(k), sx(i + 1, k), sy(k));
            canvas.line(sx(i, k), sy(k), sx(i, k + 1), sy(k + 1));
            canvas.line(sx(i, k), sy(k), sx(i + 1, k - 1), sy(k - 1));
        }
    }

    // the chord
    int32_t pi[3], pk[3];
    for (int role = 0; role < 3; ++role) {
        walk.rolePosition(role, pi[role], pk[role]);
    }
    canvas.setColor(ColorFill);
    fillTriangle(canvas, sx(pi[0], pk[0]), sy(pk[0]), sx(pi[1], pk[1]), sy(pk[1]), sx(pi[2], pk[2]), sy(pk[2]));

    // the recent path, through the middle of each chord
    canvas.setColor(ColorPath);
    for (int n = 1; n < _historyCount; ++n) {
        float ai, ak, bi, bk;
        chordCenter(_history[n - 1].i, _history[n - 1].k, _history[n - 1].minor, ai, ak);
        chordCenter(_history[n].i, _history[n].k, _history[n].minor, bi, bk);
        canvas.line(sx(ai, ak), sy(ak), sx(bi, bk), sy(bk));
    }

    // note names on every spot; the chord's notes bright, the one heard inverted
    for (int32_t k = k0 - Rows; k <= k0 + Rows; ++k) {
        for (int32_t i = i0 - Columns - Rows; i <= i0 + Columns + Rows; ++i) {
            int x = int(sx(i, k));
            int y = int(sy(k));
            if (x < -8 || x > GridRight + 8 || y < 0 || y > 70) {
                continue;
            }
            int note = Tonnetz::spotNote(grid, i, k);
            int semitones = walk.isKeyed() ?
                Tonnetz::toSemitones(grid, note + offset.steps) + offset.semitones :
                note + offset.semitones;
            FixedStringBuilder<4> name;
            Types::printNote(name, Tonnetz::floorMod(semitones, 12));

            int role = -1;
            for (int r = 0; r < 3; ++r) {
                if (pi[r] == i && pk[r] == k) {
                    role = r;
                }
            }
            // a box keeps the grid lines off the name: the chord's own sit on its fill
            int w = canvas.textWidth(name) + 2;
            canvas.setColor(role >= 0 ? ColorFill : 0);
            canvas.fillRect(x - w / 2, y - 3, w, 7);
            drawLabel(canvas, x - w / 2 + 1, y + 2, name, role >= 0 ? ColorChord : ColorNote, role == walk.movedRole());
        }
    }
}

void TonnetzPage::drawNotes(Canvas &canvas, const NoteTrackEngine &trackEngine) {
    const auto &walk = trackEngine.tonnetz();
    auto offset = trackEngine.tonnetzOffset();

    // the three notes with their octaves (0 V is C4), the one heard inverted
    for (int role = 0; role < 3; ++role) {
        FixedStringBuilder<8> name;
        Types::printMidiNote(name, 60 + walk.outputSemitones(role, offset));
        drawLabel(canvas, PanelX + 1 + role * 26, 16, name, ColorChord, role == walk.movedRole());
    }

    // the recent notes by pitch, one pixel per semitone, around the latest
    if (_historyCount == 0) {
        return;
    }
    int center = _history[_historyCount - 1].semitones;
    int middle = (PlotTop + PlotBottom) / 2;
    auto plotY = [&] (int semitones) { return middle - (semitones - center); };

    // dotted lines at each octave of C
    canvas.setColor(ColorLines);
    for (int y = PlotTop; y <= PlotBottom; ++y) {
        if (Tonnetz::floorMod(center + middle - y, 12) == 0) {
            for (int x = PanelX; x < 256; x += 2) {
                canvas.point(x, y);
            }
        }
    }

    for (int n = 0; n < _historyCount; ++n) {
        int y = plotY(_history[n].semitones);
        if (y < PlotTop || y > PlotBottom) {
            continue;
        }
        canvas.setColor(n == _historyCount - 1 ? ColorChord : ColorNote);
        canvas.fillRect(PanelX + n * 4, y, 3, 1);
    }
}
