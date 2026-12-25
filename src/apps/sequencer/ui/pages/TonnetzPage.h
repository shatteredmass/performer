#pragma once

#include "BasePage.h"

#include "model/Tonnetz.h"

class NoteTrackEngine;
class NoteSequence;

// View-only page showing the selected track's Tonnetz walk live:
// the grid around the current chord on the left, the chord's notes and a plot
// of the recent notes by pitch on the right.
class TonnetzPage : public BasePage {
public:
    TonnetzPage(PageManager &manager, PageContext &context);

    virtual void enter() override;

    virtual void draw(Canvas &canvas) override;
    virtual void updateLeds(Leds &leds) override;

private:
    void follow(const NoteTrackEngine &trackEngine);
    void drawGrid(Canvas &canvas, const NoteTrackEngine &trackEngine);
    void drawNotes(Canvas &canvas, const NoteTrackEngine &trackEngine);

    static constexpr int HistorySize = 19;

    // one entry per frame in which the walk moved
    struct Entry {
        int32_t i;
        int32_t k;
        bool minor;
        int8_t semitones;   // the moved note, in semitones from 0 V
    };

    Entry _history[HistorySize];
    int _historyCount = 0;
    int _trackIndex = -1;
    const NoteSequence *_sequence = nullptr;
    uint32_t _moveCount = 0;
    uint32_t _restartCount = 0;
};
