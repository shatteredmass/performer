#pragma once

#include "BasePage.h"

#include "ui/model/EnvelopeSequenceListModel.h"

// Envelope page (Page + step 1): draws the selected Envelope and is the one place its shape is
// edited, with the step buttons (which Envelope), the function keys (which setting) and the encoder.
class EnvelopeSequenceEditPage : public BasePage {
public:
    EnvelopeSequenceEditPage(PageManager &manager, PageContext &context);

    virtual void enter() override;
    virtual void exit() override;

    virtual void draw(Canvas &canvas) override;
    virtual void updateLeds(Leds &leds) override;

    virtual void keyDown(KeyEvent &event) override;
    virtual void keyUp(KeyEvent &event) override;
    virtual void keyPress(KeyPressEvent &event) override;
    virtual void encoder(EncoderEvent &event) override;

    // Layers: what the encoder edits. Each function key has a group of them.
    enum class Layer : uint8_t {
        Rise, RiseCurve, RiseSource,
        Top, TopSource,
        Fall, FallCurve, FallSource,
        Low, High,
        Start, Peak, Release, End,
        Last
    };

    Layer layer() const { return _layer; }
    uint8_t selectedEnvelopes() const { return _selected; }

private:
    typedef EnvelopeTrack::Envelope Envelope;
    typedef EnvelopeTrack::Event Event;
    typedef EnvelopeTrack::Segment Segment;

    enum Function { RiseKey, TopKey, FallKey, LevelKey, EventKey, FunctionCount };

    static Function functionOf(Layer layer);
    static Layer firstLayer(Function function);
    static Layer nextLayer(Layer layer);
    static const char *layerName(Layer layer);
    static bool isEventLayer(Layer layer) { return functionOf(layer) == EventKey; }
    static Event eventOf(Layer layer) { return Event(int(layer) - int(Layer::Start)); }

    EnvelopeTrack &track() const { return _project.selectedTrack().envelopeTrack(); }
    EnvelopeTrack::Sequence &sequence() const { return track().sequence(_project.selectedPatternIndex()); }
    int primary() const { return _project.selectedEnvelopeIndex(); }
    void selectEnvelope(int index, bool add);

    // index of the Envelope playing on the shown pattern, or -1
    int playingEnvelope() const;

    void editSelected(int value, bool fine);
    void editLayer(Envelope &envelope, int value, bool fine) const;
    static void editLength(Segment &segment, int index, int value, bool fine, bool max);
    static void shiftLevels(Envelope &envelope, int mv);
    void toggleTarget(int trackIndex);

    void drawEnvelope(Canvas &canvas, const Envelope &envelope, bool inUse);
    void drawPanel(Canvas &canvas, const Envelope &envelope);
    void drawSelector(Canvas &canvas);

    void contextShow();
    void contextAction(int index);
    void initEnvelopes();

    void quickEdit(int index);

    Layer _layer = Layer::Rise;
    uint8_t _selected = 1;      // bitmask of selected Envelopes; always holds primary()

    // function key held: tapping the key of the current group again cycles its layers when the
    // key is released, unless the encoder was turned while it was held (then it was hold-to-edit)
    int _heldFunction = -1;
    bool _cycleOnRelease = false;
    bool _turnedWhileHeld = false;

    EnvelopeSequenceListModel _listModel; // quick edit of the Envelope count and Play Order
};
