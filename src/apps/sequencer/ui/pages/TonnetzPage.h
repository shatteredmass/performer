#pragma once

#include "BasePage.h"

#include "model/Tonnetz.h"

#include "engine/TonnetzPreview.h"

#include "ui/painters/WalkCamera.h"

class NoteTrackEngine;
class NoteSequence;

// View-only page showing the selected track's Tonnetz walk live:
// the Walk View on the left, the chord's notes and a plot of the recent notes
// by pitch on the right.
class TonnetzPage : public BasePage {
public:
    TonnetzPage(PageManager &manager, PageContext &context);

    virtual void enter() override;

    virtual void draw(Canvas &canvas) override;
    virtual void updateLeds(Leds &leds) override;

private:
    void follow(const NoteTrackEngine &trackEngine);
    void drawNotes(Canvas &canvas, const TonnetzPreview::Result &view);

    static constexpr int HistorySize = 19;

    // the moved note, in semitones from 0 V, for each frame in which the walk moved
    int8_t _history[HistorySize];
    int _historyCount = 0;
    int _trackIndex = -1;
    const NoteSequence *_sequence = nullptr;
    uint32_t _moveCount = 0;
    uint32_t _restartCount = 0;
    WalkCamera _camera;
};
