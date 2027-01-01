#pragma once

#include "SequenceState.h"

#include "model/NoteSequence.h"
#include "model/Tonnetz.h"
#include "model/TonnetzTrail.h"

#include <cstdint>

// Works out what a Tonnetz walk will do, for the Walk View: where it will be, and the
// notes the next moves will play (the Next Notes).
//
// Live: the Walk as it is, and the Next Notes of the next step that moves.
// Preview: the Walk as it will be when a given step next plays, and that step's Next Notes.
//
// Nothing is left to chance: every step with a gate plays, every ratchet hit is a move,
// and probability, conditions, fills and length variation are ignored.
namespace TonnetzPreview {

static constexpr int MaxNext = 8;

enum class Status : uint8_t {
    Ok,         // the Next Notes are known
    NoGate,     // the step has no gate, so it makes no move
    NoMove,     // the step's move is None, so it makes no move
    Home,       // the step's move is Home: the walk returns to the home chord, starting over
    Unknown,    // the next move can't be known (Random), or no step moves
};

struct Input {
    Tonnetz walk;                   // the walk to start from
    Tonnetz::Offset offset;
    TonnetzTrail trail;
    SequenceState state;            // the step pointer to start from
    const NoteSequence *sequence = nullptr;
    int rotate = 0;
    int lengthBias = 0;
    uint32_t divisor = 0;           // ticks per step
    bool triggerAdvance = false;    // every trigger moves, gate or not, one move each
    NoteSequence::StepMove cvMove = NoteSequence::StepMove::None;  // the move a CV source gives now
    int target = -1;                // the step to preview, or -1 for the next step that moves
};

// A note the next step will play. The spot is where the move goes, as an offset from the
// current note's spot (in the frame of the current walk, before any fold), and the
// semitones are the note that plays, from 0 V. A refused move plays the current note again;
// its spot is where it would have gone.
struct Next {
    int8_t di;
    int8_t dk;
    int8_t semitones;
    bool refused;
};

struct Result {
    Tonnetz walk;                   // the current walk: as it is, or as it will be before the step
    Tonnetz::Offset offset;         // the walk's, for Tonnetz::outputSemitones() and note names
    TonnetzTrail trail;
    Next next[MaxNext];
    int nextCount = 0;
    int step = -1;                  // the step the Next Notes belong to, or -1
    Status status = Status::Unknown;
};

Result compute(const Input &input);

} // namespace TonnetzPreview
