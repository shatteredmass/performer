#pragma once

// Shared helpers for the Tonnetz simulator tests, on top of the headless
// device rig from the Envelope Track tests.

#include "envelope_rig.h"

#include "engine/NoteTrackEngine.h"
#include "model/Tonnetz.h"

#include <cmath>
#include <string>
#include <vector>

typedef NoteSequence::StepMove StepMove;
typedef Tonnetz::Grid Grid;
typedef Tonnetz::StartChord StartChord;

static constexpr int StepMs = 125;  // a 16th at 120 BPM, the default divisor

static NoteSequence &noteSequence(Project &project, int track = 0, int pattern = 0) {
    return project.track(track).noteTrack().sequence(pattern);
}

static NoteTrackEngine &noteEngine(Rig &rig, int track = 0) {
    return rig.engine().trackEngine(track).as<NoteTrackEngine>();
}

static StepMove moveFromChar(char c) {
    switch (c) {
    case 'P': return StepMove::P;
    case 'L': return StepMove::L;
    case 'R': return StepMove::R;
    case 'H': return StepMove::Home;
    default:  return StepMove::None;
    }
}

// Fills moves from a string of 'P', 'L', 'R', 'H' (home) and 'N' (no move), starting at step 0.
static void setMoves(NoteSequence &sequence, const char *moves) {
    for (int i = 0; moves[i] && i < CONFIG_STEP_COUNT; ++i) {
        sequence.step(i).setTonnetzMove(moveFromChar(moves[i]));
    }
}

static void setAllGates(NoteSequence &sequence, bool gate = true) {
    for (int i = 0; i < CONFIG_STEP_COUNT; ++i) {
        sequence.step(i).setGate(gate);
    }
}

static int semitonesFromVolts(float volts) {
    return int(std::lround(volts * 12.f));
}

// Moved notes, in semitones from 0 V, of a fresh walk making the given moves.
static std::vector<int> referenceWalk(Grid grid, StartChord start, const std::vector<StepMove> &moves, Tonnetz::Offset offset = { 0, 0 }) {
    Tonnetz t;
    t.reset(grid, start);
    std::vector<int> notes;
    for (auto move : moves) {
        if (move == StepMove::Home) {
            // Home starts over: back to the home chord (the engine resets and folds)
            t.reset(grid, start);
            t.fold(offset);
        } else {
            t.applyMove(NoteSequence::toTonnetzMove(move), offset);
        }
        notes.push_back(t.outputSemitones(t.movedRole(), offset));
    }
    return notes;
}

// The reference walk under the range the engine actually uses for the track, so refusals and
// folding match what the engine does. Read the offset after the settings that shape it are set.
static std::vector<int> engineWalk(Rig &rig, Grid grid, StartChord start, const std::vector<StepMove> &moves, int track = 0) {
    return referenceWalk(grid, start, moves, noteEngine(rig, track).tonnetzOffset());
}

static std::vector<StepMove> repeatMoves(const char *moves, int count) {
    std::vector<StepMove> result;
    int n = int(std::strlen(moves));
    for (int i = 0; i < count; ++i) {
        result.push_back(moveFromChar(moves[i % n]));
    }
    return result;
}

// The CV Level mapping from the spec (NoteTrackEngine::tonnetzCvMoveFrom): the move each
// voltage gives, for a buffer centred on 0 V and a split on either side. Comparisons are
// strict, so exactly +-buffer is None and exactly the split is L.
static std::vector<StepMove> levelMoves(const std::vector<float> &volts, float bufferVolts, float splitVolts) {
    std::vector<StepMove> moves;
    for (float v : volts) {
        if (v > bufferVolts) {
            moves.push_back(splitVolts > bufferVolts ? (v > splitVolts ? StepMove::R : StepMove::L) : StepMove::R);
        } else if (v < -bufferVolts) {
            moves.push_back(splitVolts < -bufferVolts ? (v < splitVolts ? StepMove::P : StepMove::L) : StepMove::P);
        } else {
            moves.push_back(StepMove::None);
        }
    }
    return moves;
}

// The CV Slope mapping: rising since the previous reading is P, falling is R, flat is None.
// The first reading compares with 0 V, as the engine's reset does.
static std::vector<StepMove> slopeMoves(const std::vector<float> &volts) {
    std::vector<StepMove> moves;
    float prev = 0.f;
    for (float v : volts) {
        moves.push_back(v > prev ? StepMove::P : v < prev ? StepMove::R : StepMove::None);
        prev = v;
    }
    return moves;
}

static std::string notesToString(const std::vector<int> &notes, size_t max = 24) {
    std::string s;
    for (size_t i = 0; i < notes.size() && i < max; ++i) {
        s += std::to_string(notes[i]);
        s += i + 1 < notes.size() ? " " : "";
    }
    if (notes.size() > max) {
        s += " ...";
    }
    return s;
}

// Watches a note track's gate and CV after every engine pass.
struct Watch {
    int track = 0;
    bool lastGate = false;
    float lastCv = 0.f;
    std::vector<int> notes;         // CV in semitones at each gate rise
    std::vector<uint32_t> times;    // time of each gate rise
    std::vector<float> cvs;         // CV in volts at each gate rise
    int cvChangesWithoutRise = 0;   // CV changes on a pass with no gate rise

    void pass(Rig &rig) {
        auto &e = noteEngine(rig, track);
        bool gate = e.gateOutput(0);
        float cv = e.cvOutput(0);
        bool rise = gate && !lastGate;
        if (rise) {
            notes.push_back(semitonesFromVolts(cv));
            cvs.push_back(cv);
            times.push_back(rig.now());
        } else if (cv != lastCv) {
            ++cvChangesWithoutRise;
        }
        lastGate = gate;
        lastCv = cv;
    }

    void clear() {
        notes.clear();
        times.clear();
        cvs.clear();
        cvChangesWithoutRise = 0;
    }
};

// Checks that observed notes start with the expected ones.
#define CHECK_NOTES(_observed_, _expected_) do { \
    const auto &obs_ = (_observed_); \
    const auto &exp_ = (_expected_); \
    bool ok_ = obs_.size() >= exp_.size(); \
    for (size_t i_ = 0; ok_ && i_ < exp_.size(); ++i_) { ok_ = obs_[i_] == exp_[i_]; } \
    CHECK(ok_, "notes\n      got      %s\n      expected %s", notesToString(obs_).c_str(), notesToString(exp_).c_str()); \
} while (0)
