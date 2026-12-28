#include "EnvelopeSequenceEditPage.h"

#include "Pages.h"

#include "ui/LedPainter.h"
#include "ui/painters/WindowPainter.h"

#include "core/utils/StringBuilder.h"

enum class ContextAction {
    Init,
    Last
};

static const ContextMenuModel::Item contextMenuItems[] = {
    { "INIT" },
};

static const char *functionNames[] = { "RISE", "TOP", "FALL", "LEVEL", "EVENT" };

// quick edit (Page + steps 9-16): rows of the Sequence page, -1 for none
static const int quickEditRows[8] = {
    EnvelopeSequenceListModel::EnvelopeCount,
    EnvelopeSequenceListModel::PlayOrder,
    -1, -1, -1, -1, -1, -1
};

// drawing area (the header and footer take 9 rows each)
static const int PlotX = 28;
static const int PlotW = 172;
static const int PlotTop = 14;
static const int PlotBottom = 42;
static const int MinSegmentW = 10;
static const int PanelX = 208;

EnvelopeSequenceEditPage::EnvelopeSequenceEditPage(PageManager &manager, PageContext &context) :
    BasePage(manager, context)
{}

void EnvelopeSequenceEditPage::enter() {
    _heldFunction = -1;
    _listModel.setTrack(track());
    _listModel.setProject(_project);
    _selected = 1 << primary();
    _heldFunction = -1;
}

void EnvelopeSequenceEditPage::exit() {
    _heldFunction = -1;
}

//----------------------------------------
// Layers
//----------------------------------------

EnvelopeSequenceEditPage::Function EnvelopeSequenceEditPage::functionOf(Layer layer) {
    switch (layer) {
    case Layer::Rise: case Layer::RiseCurve: case Layer::RiseSource:
        return RiseKey;
    case Layer::Top: case Layer::TopSource:
        return TopKey;
    case Layer::Fall: case Layer::FallCurve: case Layer::FallSource:
        return FallKey;
    case Layer::Low: case Layer::High:
        return LevelKey;
    default:
        return EventKey;
    }
}

EnvelopeSequenceEditPage::Layer EnvelopeSequenceEditPage::firstLayer(Function function) {
    static const Layer layers[] = { Layer::Rise, Layer::Top, Layer::Fall, Layer::Low, Layer::Start };
    return layers[function];
}

EnvelopeSequenceEditPage::Layer EnvelopeSequenceEditPage::nextLayer(Layer layer) {
    switch (layer) {
    case Layer::Rise:       return Layer::RiseCurve;
    case Layer::RiseCurve:  return Layer::RiseSource;
    case Layer::RiseSource: return Layer::Rise;
    case Layer::Top:        return Layer::TopSource;
    case Layer::TopSource:  return Layer::Top;
    case Layer::Fall:       return Layer::FallCurve;
    case Layer::FallCurve:  return Layer::FallSource;
    case Layer::FallSource: return Layer::Fall;
    case Layer::Low:        return Layer::High;
    case Layer::High:       return Layer::Low;
    case Layer::Start:      return Layer::Peak;
    case Layer::Peak:       return Layer::Release;
    case Layer::Release:    return Layer::End;
    case Layer::End:        return Layer::Start;
    case Layer::Last:       break;
    }
    return Layer::Rise;
}

const char *EnvelopeSequenceEditPage::layerName(Layer layer) {
    switch (layer) {
    case Layer::Rise:       return "RISE";
    case Layer::RiseCurve:  return "RISE CURVE";
    case Layer::RiseSource: return "RISE SOURCE";
    case Layer::Top:        return "TOP";
    case Layer::TopSource:  return "TOP SOURCE";
    case Layer::Fall:       return "FALL";
    case Layer::FallCurve:  return "FALL CURVE";
    case Layer::FallSource: return "FALL SOURCE";
    case Layer::Low:        return "LOW";
    case Layer::High:       return "HIGH";
    case Layer::Start:      return "START";
    case Layer::Peak:       return "PEAK";
    case Layer::Release:    return "RELEASE";
    case Layer::End:        return "END";
    case Layer::Last:       break;
    }
    return "";
}

//----------------------------------------
// Keys and encoder
//----------------------------------------

void EnvelopeSequenceEditPage::keyDown(KeyEvent &event) {
    const auto &key = event.key();
    if (key.isFunction() && !key.pageModifier()) {
        auto function = Function(key.function());
        if (key.shiftModifier() || functionOf(_layer) != function) {
            // another group (or SHIFT): select its first layer right away, so hold-and-turn works
            _layer = firstLayer(function);
            _cycleOnRelease = false;
        } else {
            // same group: cycle on release, unless the key is used to hold-and-turn
            _cycleOnRelease = true;
        }
        _heldFunction = function;
        _turnedWhileHeld = false;
        event.consume();
    }
}

void EnvelopeSequenceEditPage::keyUp(KeyEvent &event) {
    const auto &key = event.key();
    if (key.isFunction() && key.function() == _heldFunction) {
        if (_cycleOnRelease && !_turnedWhileHeld) {
            _layer = nextLayer(_layer);
        }
        _heldFunction = -1;
        event.consume();
    }
}

void EnvelopeSequenceEditPage::keyPress(KeyPressEvent &event) {
    const auto &key = event.key();

    if (key.isContextMenu()) {
        contextShow();
        event.consume();
        return;
    }

    if (key.isQuickEdit()) {
        quickEdit(key.quickEdit());
        event.consume();
        return;
    }

    if (key.pageModifier()) {
        return;
    }

    if (key.isFunction()) {
        // handled on key down / up
        event.consume();
        return;
    }

    if (key.isStep()) {
        int step = key.step();
        if (step < EnvelopeTrack::MaxEnvelopes) {
            // holding another of steps 1-4 adds to the selection
            bool add = false;
            for (int i = 0; i < EnvelopeTrack::MaxEnvelopes; ++i) {
                if (i != step && globalKeyState()[MatrixMap::fromStep(i)]) {
                    add = true;
                }
            }
            selectEnvelope(step, add);
        } else if (isEventLayer(_layer)) {
            if (step < 8) {
                track().togglePulse(Event(step - 4));
            } else {
                toggleTarget(step - 8);
            }
        }
        event.consume();
        return;
    }

    if (key.isLeft()) {
        selectEnvelope(primary() - 1, false);
        event.consume();
    }
    if (key.isRight()) {
        selectEnvelope(primary() + 1, false);
        event.consume();
    }
}

void EnvelopeSequenceEditPage::encoder(EncoderEvent &event) {
    if (_heldFunction >= 0) {
        _turnedWhileHeld = true;
    }
    editSelected(event.value(), event.pressed() || globalKeyState()[Key::Shift]);
    event.consume();
}

void EnvelopeSequenceEditPage::selectEnvelope(int index, bool add) {
    index = clamp(index, 0, EnvelopeTrack::MaxEnvelopes - 1);
    _project.setSelectedEnvelopeIndex(index);
    _selected = add ? (_selected | (1 << index)) : (1 << index);
}

void EnvelopeSequenceEditPage::editSelected(int value, bool fine) {
    for (int i = 0; i < EnvelopeTrack::MaxEnvelopes; ++i) {
        if (!(_selected & (1 << i))) {
            continue;
        }
        auto &envelope = sequence().envelope(i);
        if (_heldFunction >= RiseKey && _heldFunction <= FallKey) {
            // hold a Segment key and turn: its length, or its Max when Sampled
            editLength(envelope.segment(_heldFunction), _heldFunction, value, fine, true);
        } else if (_heldFunction == LevelKey) {
            // hold LEVEL and turn: Low and High together
            shiftLevels(envelope, value * (fine ? 10 : 100));
        } else {
            editLayer(envelope, value, fine);
        }
    }
}

void EnvelopeSequenceEditPage::editLayer(Envelope &envelope, int value, bool fine) const {
    int segment = functionOf(_layer); // RiseKey, TopKey, FallKey match Envelope::Rise, Top, Fall
    switch (_layer) {
    case Layer::Rise:
    case Layer::Top:
    case Layer::Fall:
        editLength(envelope.segment(segment), segment, value, fine, false);
        break;
    case Layer::RiseSource:
    case Layer::TopSource:
    case Layer::FallSource: {
        auto &s = envelope.segment(segment);
        s.setSource(s.source() + value);
        break;
    }
    case Layer::RiseCurve:
        envelope.setRiseResponse(ModelUtils::adjustedEnum(envelope.riseResponse(), value));
        break;
    case Layer::FallCurve:
        envelope.setFallResponse(ModelUtils::adjustedEnum(envelope.fallResponse(), value));
        break;
    case Layer::Low:
        envelope.setLevelLow(envelope.levelLow() + value * (fine ? 10 : 100));
        break;
    case Layer::High:
        envelope.setLevelHigh(envelope.levelHigh() + value * (fine ? 10 : 100));
        break;
    case Layer::Start:
    case Layer::Peak:
    case Layer::Release:
    case Layer::End:
        envelope.setChance(eventOf(_layer), envelope.chance(eventOf(_layer)) + value);
        break;
    case Layer::Last:
        break;
    }
}

// A Segment's Fixed length, or when Sampled its Min (or its Max with max). Only Top can be 0 (Off).
void EnvelopeSequenceEditPage::editLength(Segment &segment, int index, int value, bool fine, bool max) {
    int step = value * (fine ? 1 : 5);
    if (!segment.isSampled()) {
        segment.editFixedLength(value, fine, index == Envelope::Top);
    } else if (max) {
        segment.setMaxIndex(segment.maxIndex() + step);
    } else {
        segment.setMinIndex(segment.minIndex() + step);
    }
}

// Moves Low and High together by mv, keeping the range inside -5..+5 V.
void EnvelopeSequenceEditPage::shiftLevels(Envelope &envelope, int mv) {
    int low = envelope.levelLow();
    int high = envelope.levelHigh();
    int delta = clamp(mv, -5000 - low, 5000 - high);
    if (delta > 0) {
        envelope.setLevelHigh(high + delta);
        envelope.setLevelLow(low + delta);
    } else {
        envelope.setLevelLow(low + delta);
        envelope.setLevelHigh(high + delta);
    }
}

void EnvelopeSequenceEditPage::toggleTarget(int trackIndex) {
    Event event = eventOf(_layer);
    uint8_t bit = 1 << trackIndex;
    // all selected Envelopes follow the shown one
    bool on = !(sequence().envelope(primary()).targets(event) & bit);
    for (int i = 0; i < EnvelopeTrack::MaxEnvelopes; ++i) {
        if (_selected & (1 << i)) {
            auto &envelope = sequence().envelope(i);
            uint8_t targets = envelope.targets(event);
            envelope.setTargets(event, on ? (targets | bit) : (targets & ~bit));
        }
    }
}

int EnvelopeSequenceEditPage::playingEnvelope() const {
    const auto &trackEngine = _engine.selectedTrackEngine();
    if (trackEngine.trackMode() != Track::TrackMode::Envelope) {
        return -1;
    }
    const auto &envelopeEngine = trackEngine.as<EnvelopeTrackEngine>();
    if (!envelopeEngine.runActive() || envelopeEngine.pattern() != _project.selectedPatternIndex()) {
        return -1;
    }
    return envelopeEngine.runEnvelopeIndex();
}

//----------------------------------------
// Drawing
//----------------------------------------

void EnvelopeSequenceEditPage::draw(Canvas &canvas) {
    WindowPainter::clear(canvas);
    WindowPainter::drawHeader(canvas, _model, _engine, "ENVELOPE");
    WindowPainter::drawActiveFunction(canvas, layerName(_layer));
    WindowPainter::drawFooter(canvas, functionNames, pageKeyState(), int(functionOf(_layer)));

    const auto &sequence = this->sequence();
    const auto &envelope = sequence.envelope(primary());

    canvas.setFont(Font::Tiny);
    canvas.setBlendMode(BlendMode::Set);

    drawEnvelope(canvas, envelope, primary() < sequence.envelopeCount());
    drawPanel(canvas, envelope);
    drawSelector(canvas);
}

void EnvelopeSequenceEditPage::drawEnvelope(Canvas &canvas, const Envelope &envelope, bool inUse) {
    const int height = PlotBottom - PlotTop;
    auto yOf = [height] (float level) { return PlotBottom - level * height; };

    // Segment widths follow the lengths (Sampled at their Min), with a minimum width so a short
    // Segment beside a long one stays visible; a Top of 0 has no width
    float lengths[Envelope::SegmentCount];
    float sum = 0.f;
    int nonZero = 0;
    for (int s = 0; s < Envelope::SegmentCount; ++s) {
        const auto &segment = envelope.segment(s);
        lengths[s] = EnvelopeTrack::lengthIndexToMs(segment.isSampled() ? segment.minIndex() : segment.fixedIndex());
        if (lengths[s] > 0.f) {
            sum += lengths[s];
            ++nonZero;
        }
    }
    int widths[Envelope::SegmentCount];
    int spare = PlotW - nonZero * MinSegmentW;
    int total = 0;
    for (int s = 0; s < Envelope::SegmentCount; ++s) {
        widths[s] = lengths[s] > 0.f ? MinSegmentW + int(spare * lengths[s] / sum) : 0;
        total += widths[s];
    }
    widths[Envelope::Fall] += PlotW - total; // rounding; Fall is never 0
    int xs[Envelope::SegmentCount + 1];
    xs[0] = PlotX;
    for (int s = 0; s < Envelope::SegmentCount; ++s) {
        xs[s + 1] = xs[s] + widths[s];
    }

    Function function = functionOf(_layer);
    uint8_t bright = inUse ? 0xf : 0x8;
    uint8_t dim = inUse ? 0x6 : 0x3;
    auto segmentColor = [&] (int s) {
        if (function <= FallKey) {
            return int(function) == s ? bright : dim;
        }
        return inUse ? uint8_t(0xa) : uint8_t(0x5);
    };

    // reference lines at Low and High; in the Level layers the edited one is bright
    bool levelBoth = _heldFunction == LevelKey;
    for (int level = 0; level < 2; ++level) {
        bool edited = function == LevelKey && (levelBoth || (level == 1) == (_layer == Layer::High));
        canvas.setColor(edited ? 0xf : 0x3);
        int y = level ? PlotTop : PlotBottom;
        for (int x = PlotX; x < PlotX + PlotW; x += edited ? 2 : 4) {
            canvas.point(x, y);
        }
    }

    // Level Range voltages at the left
    {
        FixedStringBuilder<8> str;
        canvas.setColor(function == LevelKey && (levelBoth || _layer == Layer::High) ? 0xf : 0x7);
        str("%+.1f", envelope.levelHigh() * 0.001f);
        canvas.drawText(0, PlotTop + 3, str);
        str.reset();
        canvas.setColor(function == LevelKey && (levelBoth || _layer == Layer::Low) ? 0xf : 0x7);
        str("%+.1f", envelope.levelLow() * 0.001f);
        canvas.drawText(0, PlotBottom + 2, str);
    }

    // Rise
    canvas.setColor(segmentColor(Envelope::Rise));
    float py = yOf(0.f);
    for (int i = 1; i <= widths[Envelope::Rise]; ++i) {
        float ny = yOf(EnvelopeTrack::applyResponse(envelope.riseResponse(), float(i) / widths[Envelope::Rise]));
        canvas.line(xs[0] + i - 1, py, xs[0] + i, ny);
        py = ny;
    }
    // Top
    if (widths[Envelope::Top] > 0) {
        canvas.setColor(segmentColor(Envelope::Top));
        canvas.hline(xs[1], PlotTop, widths[Envelope::Top]);
    }
    // Fall
    canvas.setColor(segmentColor(Envelope::Fall));
    py = yOf(1.f);
    for (int i = 1; i <= widths[Envelope::Fall]; ++i) {
        float ny = yOf(EnvelopeTrack::applyResponse(envelope.fallResponse(), 1.f - float(i) / widths[Envelope::Fall]));
        canvas.line(xs[2] + i - 1, py, xs[2] + i, ny);
        py = ny;
    }

    // lengths under the Segments, where they fit ("~" marks a Sampled Segment, drawn at its Min)
    for (int s = 0; s < Envelope::SegmentCount; ++s) {
        if (widths[s] == 0) {
            continue;
        }
        FixedStringBuilder<16> str;
        EnvelopeTrack::printLength(str, lengths[s]);
        if (envelope.segment(s).isSampled()) {
            str("~");
        }
        int textWidth = canvas.textWidth(str);
        if (textWidth <= widths[s]) {
            canvas.setColor(segmentColor(s));
            canvas.drawText(xs[s] + (widths[s] - textWidth) / 2, PlotBottom + 9, str);
        }
    }

    // Events: markers, the shown one bright; pulse marks below
    if (function == EventKey) {
        for (int e = 0; e < EnvelopeTrack::EventCount; ++e) {
            int x = xs[e];
            canvas.setColor(e == int(eventOf(_layer)) ? 0xf : 0x4);
            for (int y = PlotTop; y <= PlotBottom; y += 2) {
                canvas.point(x, y);
            }
            if (track().pulseOn(Event(e))) {
                canvas.setColor(track().gateMode() == EnvelopeTrack::GateMode::Pulse ? 0xf : 0x6);
                canvas.fillRect(x - 1, PlotBottom + 2, 3, 2);
            }
        }
    }

    // a dot follows the Run while this Envelope plays
    if (playingEnvelope() == primary()) {
        const auto &envelopeEngine = _engine.selectedTrackEngine().as<EnvelopeTrackEngine>();
        int segment = envelopeEngine.segment();
        float t = envelopeEngine.segmentProgress();
        float level = 1.f;
        if (segment == Envelope::Rise) {
            level = EnvelopeTrack::applyResponse(envelope.riseResponse(), t);
        } else if (segment == Envelope::Fall) {
            level = EnvelopeTrack::applyResponse(envelope.fallResponse(), 1.f - t);
        }
        int x = xs[segment] + int(t * widths[segment]);
        int y = int(yOf(level));
        canvas.setColor(0xf);
        canvas.fillRect(x - 1, y - 1, 3, 3);
    }
}

void EnvelopeSequenceEditPage::drawPanel(Canvas &canvas, const Envelope &envelope) {
    static const int lineY[] = { 27, 35, 43, 51 };
    Function function = functionOf(_layer);

    auto line = [&] (int index, bool highlight, const char *text) {
        canvas.setColor(highlight ? 0xf : 0x7);
        canvas.drawText(PanelX, lineY[index], text);
    };

    FixedStringBuilder<16> str;

    if (function <= FallKey) {
        int s = int(function);
        const auto &segment = envelope.segment(s);
        bool holdingMax = _heldFunction == int(function) && segment.isSampled();

        str("%s ", s == 0 ? "RISE" : s == 1 ? "TOP" : "FALL");
        if (segment.isSampled()) {
            str("CV%d", segment.source());
        } else {
            str("FIXED");
        }
        line(0, _layer == Layer::RiseSource || _layer == Layer::TopSource || _layer == Layer::FallSource, str);

        bool lengthLayer = _layer == firstLayer(function);
        str.reset();
        if (segment.isSampled()) {
            str("MIN ");
            EnvelopeTrack::printLength(str, EnvelopeTrack::lengthIndexToMs(segment.minIndex()));
            line(1, lengthLayer && !holdingMax, str);
            str.reset();
            str("MAX ");
            EnvelopeTrack::printLength(str, EnvelopeTrack::lengthIndexToMs(segment.maxIndex()));
            line(2, holdingMax, str);
        } else {
            EnvelopeTrack::printLength(str, EnvelopeTrack::lengthIndexToMs(segment.fixedIndex()));
            line(1, lengthLayer || _heldFunction == int(function), str);
        }

        if (s != Envelope::Top) {
            str.reset();
            str("CURVE %s", EnvelopeTrack::responseName(s == Envelope::Rise ? envelope.riseResponse() : envelope.fallResponse()));
            line(3, _layer == Layer::RiseCurve || _layer == Layer::FallCurve, str);
        }
    } else if (function == LevelKey) {
        bool both = _heldFunction == LevelKey;
        str("HIGH %+.2fV", envelope.levelHigh() * 0.001f);
        line(0, both || _layer == Layer::High, str);
        str.reset();
        str("LOW  %+.2fV", envelope.levelLow() * 0.001f);
        line(1, both || _layer == Layer::Low, str);
    } else {
        Event event = eventOf(_layer);
        str("%s ", layerName(_layer));
        str("%.1f%%", envelope.chance(event) * 100.f / EnvelopeTrack::ChanceMax);
        line(0, true, str);
        str.reset();
        // "1-3----8": the track number where it is a Target, '-' where not
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
            str("%c", (envelope.targets(event) & (1 << t)) ? char('1' + t) : '-');
        }
        line(1, envelope.targets(event) != 0, str);
        str.reset();
        str("PULSE %s", track().pulseOn(event) ? "ON" : "OFF");
        line(2, track().pulseOn(event) && track().gateMode() == EnvelopeTrack::GateMode::Pulse, str);
        if (track().gateMode() != EnvelopeTrack::GateMode::Pulse) {
            line(3, false, "GATE NOT PULSE");
        }
    }
}

void EnvelopeSequenceEditPage::drawSelector(Canvas &canvas) {
    int count = sequence().envelopeCount();
    int playing = playingEnvelope();
    for (int i = 0; i < EnvelopeTrack::MaxEnvelopes; ++i) {
        int x = PanelX + i * 12;
        int y = 11;
        canvas.setColor(i < count ? 0xf : 0x5);
        if (_selected & (1 << i)) {
            canvas.fillRect(x, y, 9, 6);
        } else {
            canvas.drawRect(x, y, 9, 6);
        }
        if (i == playing) {
            canvas.setColor(0xf);
            canvas.hline(x, y + 8, 9);
        }
    }
}

//----------------------------------------
// LEDs
//----------------------------------------

void EnvelopeSequenceEditPage::updateLeds(Leds &leds) {
    const auto &sequence = this->sequence();
    int playing = playingEnvelope();

    for (int i = 0; i < 16; ++i) {
        leds.set(MatrixMap::fromStep(i), false, false);
    }

    // steps 1-4: red while playing, green when in use, yellow (both) when selected
    for (int i = 0; i < EnvelopeTrack::MaxEnvelopes; ++i) {
        bool selected = _selected & (1 << i);
        bool red = i == playing || selected;
        bool green = (i != playing && i < sequence.envelopeCount()) || selected;
        leds.set(MatrixMap::fromStep(i), red, green);
    }

    if (isEventLayer(_layer)) {
        Event event = eventOf(_layer);
        // steps 5-8: pulse on Start, Peak, Release, End (red marks the shown Event)
        for (int e = 0; e < EnvelopeTrack::EventCount; ++e) {
            leds.set(MatrixMap::fromStep(4 + e), e == int(event), track().pulseOn(Event(e)));
        }
        // steps 9-16: Targets of the shown Event
        uint8_t targets = sequence.envelope(primary()).targets(event);
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
            leds.set(MatrixMap::fromStep(8 + t), false, targets & (1 << t));
        }
    }

    // show quick edit keys
    if (globalKeyState()[Key::Page] && !globalKeyState()[Key::Shift]) {
        for (int i = 0; i < 8; ++i) {
            int index = MatrixMap::fromStep(i + 8);
            leds.unmask(index);
            leds.set(index, false, quickEditRows[i] >= 0);
            leds.mask(index);
        }
    }
}

//----------------------------------------
// Context menu and quick edit
//----------------------------------------

void EnvelopeSequenceEditPage::contextShow() {
    showContextMenu(ContextMenu(
        contextMenuItems,
        int(ContextAction::Last),
        [&] (int index) { contextAction(index); },
        [&] (int index) { return true; }
    ));
}

void EnvelopeSequenceEditPage::contextAction(int index) {
    switch (ContextAction(index)) {
    case ContextAction::Init:
        initEnvelopes();
        break;
    case ContextAction::Last:
        break;
    }
}

void EnvelopeSequenceEditPage::initEnvelopes() {
    for (int i = 0; i < EnvelopeTrack::MaxEnvelopes; ++i) {
        if (_selected & (1 << i)) {
            sequence().envelope(i).clear();
        }
    }
    showMessage("ENVELOPE INITIALIZED");
}

void EnvelopeSequenceEditPage::quickEdit(int index) {
    _listModel.setTrack(track());
    _listModel.setProject(_project);
    if (quickEditRows[index] >= 0) {
        _manager.pages().quickEdit.show(_listModel, quickEditRows[index]);
    }
}
