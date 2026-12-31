#include "TonnetzPage.h"

#include "engine/NoteTrackEngine.h"

#include "ui/painters/TonnetzPainter.h"
#include "ui/painters/WindowPainter.h"

#include "core/utils/StringBuilder.h"

// Screen areas: header rows 0 to 8, the Walk View in columns 0 to 177 from row 10, notes and plot
// in columns 180 to 255.
static constexpr int GridTop = 10;
static constexpr int GridWidth = 178;
static constexpr int PanelX = 180;
static constexpr int PlotTop = 22;
static constexpr int PlotBottom = 63;

// grey levels
static constexpr int ColorLines = 0x3;
static constexpr int ColorNote = 0x7;
static constexpr int ColorChord = 0xf;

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
        _camera.reset();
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
    _history[_historyCount++] = int8_t(walk.outputSemitones(walk.movedRole(), trackEngine.tonnetzOffset()));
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
    auto view = trackEngine->tonnetzPreview();
    TonnetzPainter::drawWalk(canvas, 0, GridTop, GridWidth, 64 - GridTop, view, _camera);

    // the grid may run under the header and the panel: clear them before drawing on top
    canvas.setColor(0);
    canvas.fillRect(0, 0, 256, GridTop);
    canvas.fillRect(GridWidth, GridTop, 256 - GridWidth, 64 - GridTop);
    WindowPainter::drawHeader(canvas, _model, _engine, "TONNETZ");

    drawNotes(canvas, view);
}

// The chord shown in the Walk View: stopped, where Play will start.
void TonnetzPage::drawNotes(Canvas &canvas, const TonnetzPreview::Result &view) {
    const auto &walk = view.walk;
    const auto &offset = view.offset;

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
    int center = _history[_historyCount - 1];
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
        int y = plotY(_history[n]);
        if (y < PlotTop || y > PlotBottom) {
            continue;
        }
        canvas.setColor(n == _historyCount - 1 ? ColorChord : ColorNote);
        canvas.fillRect(PanelX + n * 4, y, 3, 1);
    }
}
