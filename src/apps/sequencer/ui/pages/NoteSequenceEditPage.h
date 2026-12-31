#pragma once

#include "BasePage.h"

#include "ui/StepSelection.h"
#include "ui/model/NoteSequenceListModel.h"
#include "ui/painters/WalkCamera.h"

#include "engine/generators/SequenceBuilder.h"

#include "core/utils/Container.h"

class NoteSequenceEditPage : public BasePage {
public:
    NoteSequenceEditPage(PageManager &manager, PageContext &context);

    virtual void enter() override;
    virtual void exit() override;

    virtual void draw(Canvas &canvas) override;
    virtual void updateLeds(Leds &leds) override;

    virtual void keyDown(KeyEvent &event) override;
    virtual void keyUp(KeyEvent &event) override;
    virtual void keyPress(KeyPressEvent &event) override;
    virtual void encoder(EncoderEvent &event) override;
    virtual void midi(MidiEvent &event) override;

private:
    typedef NoteSequence::Layer Layer;

    static const int StepCount = 16;

    int stepOffset() const { return _section * StepCount; }

    void switchLayer(int functionKey, bool shift);
    int activeFunctionKey();

    void updateMonitorStep();
    void drawDetail(Canvas &canvas, const NoteSequence::Step &step);

    // the Direction layer in Tonnetz mode: steps as two rows of eight, and the Walk View
    void drawTonnetzDirection(Canvas &canvas);
    void drawTonnetzSteps(Canvas &canvas, const NoteSequence &sequence, int currentStep);
    void drawTonnetzWalk(Canvas &canvas, const NoteTrackEngine &trackEngine, const NoteSequence &sequence);

    int _monitorTrackIndex = 0; // the track whose step monitoring this page set

    void contextShow();
    void contextAction(int index);
    bool contextActionEnabled(int index) const;

    void initSequence();
    void copySequence();
    void pasteSequence();
    void duplicateSequence();
    void generateSequence();

    void quickEdit(int index);

    bool allSelectedStepsActive() const;
    void setSelectedStepsGate(bool gate);

    // In Tonnetz mode the Direction layer takes the place of the note layers;
    // in Normal mode the Direction layer shows as the Note layer.
    NoteSequence::Layer layer() const {
        auto layer = _project.selectedNoteSequenceLayer();
        bool tonnetz = _project.selectedNoteSequence().isTonnetz();
        bool noteLayer = layer == Layer::Note || layer == Layer::NoteVariationRange || layer == Layer::NoteVariationProbability;
        if (tonnetz && noteLayer) {
            return Layer::TonnetzDirection;
        }
        if (!tonnetz && layer == Layer::TonnetzDirection) {
            return Layer::Note;
        }
        return layer;
    };
    void setLayer(NoteSequence::Layer layer) { _project.setSelectedNoteSequenceLayer(layer); }

    int _section = 0;
    bool _showDetail;
    uint32_t _showDetailTicks;

    NoteSequenceListModel _listModel;

    StepSelection<CONFIG_STEP_COUNT> _stepSelection;

    Container<NoteSequenceBuilder> _builderContainer;

    // the Walk View frames afresh when the track, sequence, walk start or previewed step changes
    WalkCamera _walkCamera;
    int _walkTrackIndex = -1;
    const NoteSequence *_walkSequence = nullptr;
    uint32_t _walkRestartCount = 0;
    int _walkTarget = -1;
};
