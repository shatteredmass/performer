#include "TonnetzPreview.h"

#include "SequenceUtils.h"

#include "core/utils/Random.h"

#include <climits>

namespace TonnetzPreview {

typedef NoteSequence::TonnetzMoveSource Source;
typedef NoteSequence::StepMove StepMove;

// The hits of the step shown: each one's spot and note, starting from the result's walk.
static void addNext(Result &result, StepMove move, int hits, const Tonnetz::Offset &offset) {
    // a range that refuses nothing, to find where a refused move would have gone
    Tonnetz::Offset unlimited(offset.semitones, offset.steps, INT_MIN / 2, INT_MAX / 2);
    Tonnetz walk = result.walk;
    // the walk's played spot, from the result's current spot, in the frame before any fold
    int32_t pi = 0, pk = 0;
    for (int hit = 0; hit < hits && result.nextCount < MaxNext; ++hit) {
        int32_t i0, k0, i1, k1;
        walk.movedPosition(i0, k0);
        Tonnetz moved = walk;
        bool refused = !moved.applyMove(NoteSequence::toTonnetzMove(move), offset);
        if (refused) {
            Tonnetz wouldBe = walk;
            wouldBe.applyMove(NoteSequence::toTonnetzMove(move), unlimited);
            wouldBe.movedPosition(i1, k1);
        } else {
            moved.movedPosition(i1, k1);
        }
        int32_t di = pi + i1 - i0;
        int32_t dk = pk + k1 - k0;
        auto &next = result.next[result.nextCount++];
        next.di = int8_t(di);
        next.dk = int8_t(dk);
        next.refused = refused;
        if (!refused) {
            pi = di;
            pk = dk;
            moved.fold(offset);
            walk = moved;
        }
        next.semitones = int8_t(walk.outputSemitones(walk.movedRole(), offset));
    }
}

// The hits the engine gives a step with a gate: its ratchet, cut short by its length, with
// retrigger probability and length variation ignored.
static int stepHits(const Input &input, const NoteSequence::Step &step) {
    if (input.triggerAdvance) {
        return 1;
    }
    int length = NoteSequence::Length::clamp(step.length() + input.lengthBias) + 1;
    uint32_t stepLength = (input.divisor * length) / NoteSequence::Length::Range;
    return SequenceUtils::ratchetHits(step.retrigger() + 1, input.divisor, stepLength);
}

Result compute(const Input &input) {
    const auto &sequence = *input.sequence;
    const auto &offset = input.offset;
    auto source = sequence.tonnetzMoveSource();

    Result result;
    result.walk = input.walk;
    result.trail = input.trail;
    result.offset = offset;

    auto moveOf = [&] (const NoteSequence::Step &step) {
        return source == Source::Steps ? step.tonnetzMove() : input.cvMove;
    };
    // a Home step overrides every move source, but only where the engine reads the steps: always
    // under Sequence advance, and under trigger advance only when the source is Steps.
    bool readsStepMoves = source == Source::Steps || !input.triggerAdvance;
    auto effectiveMove = [&] (const NoteSequence::Step &step) {
        if (readsStepMoves && step.tonnetzMove() == StepMove::Home) {
            return StepMove::Home;
        }
        return moveOf(step);
    };
    auto show = [&] (int stepIndex) {
        const auto &step = sequence.step(stepIndex);
        result.step = stepIndex;
        if (!input.triggerAdvance && !step.gate()) {
            result.status = Status::NoGate;
            return;
        }
        StepMove move = effectiveMove(step);
        if (move == StepMove::None) {
            result.status = Status::NoMove;
            return;
        }
        if (move == StepMove::Home) {
            result.status = Status::Home;   // no Next Note: the walk jumps back to the home chord
            return;
        }
        addNext(result, move, stepHits(input, step), offset);
        result.status = Status::Ok;
    };

    // a random move can't be known, but a held Home step is deterministic: show it
    if (source == Source::Random) {
        if (readsStepMoves && input.target >= sequence.firstStep() && input.target <= sequence.lastStep() &&
            sequence.step(input.target).tonnetzMove() == StepMove::Home) {
            show(input.target);
        }
        return result;
    }

    // a CV move source gives every step the same move: what the walk does next is the CV move
    // now. None means the walk rests, so there is no Next Note (Status::NoMove). A Home step
    // overrides the CV, so let it fall through to the step walk below.
    if (source != Source::Steps) {
        bool targetHome = readsStepMoves && input.target >= 0 &&
            sequence.step(input.target).tonnetzMove() == StepMove::Home;
        if (!targetHome) {
            if (input.cvMove == StepMove::None) {
                result.status = Status::NoMove;
                return result;
            }
            // triggers with a CV move leave the step pointer alone: the next trigger moves by the CV
            if (input.triggerAdvance) {
                addNext(result, input.cvMove, 1, offset);
                result.status = Status::Ok;
                return result;
            }
        }
    }

    int firstStep = sequence.firstStep();
    int lastStep = sequence.lastStep();
    auto runMode = sequence.runMode();

    // a random run order: the next step can't be known, and a held step is shown from the walk now
    if (runMode == Types::RunMode::Random || runMode == Types::RunMode::RandomWalk) {
        if (input.target >= firstStep && input.target <= lastStep) {
            show(input.target);
        }
        return result;
    }

    // step through in run order, making the moves of the steps in between. A None step is
    // silent: skipped like an ungated step, so the Next Note still points at a real move.
    SequenceState state = input.state;
    Random rng;
    int limit = 2 * (lastStep - firstStep + 1) + 1;
    for (int n = 0; n < limit; ++n) {
        state.advanceFree(runMode, firstStep, lastStep, rng);
        int stepIndex = SequenceUtils::rotateStep(state.step(), firstStep, lastStep, input.rotate);
        const auto &step = sequence.step(stepIndex);
        StepMove move = effectiveMove(step);
        bool moves = (input.triggerAdvance || step.gate()) && move != StepMove::None;
        if (input.target < 0 ? moves : stepIndex == input.target) {
            show(stepIndex);
            return result;
        }
        if (moves) {
            if (move == StepMove::Home) {
                // start over: reset the walk to the home chord and clear the Trail
                result.walk.reset(sequence.tonnetzGrid(), sequence.tonnetzStartChord());
                result.walk.fold(offset);
                result.trail.clear();
            } else {
                for (int hit = stepHits(input, step); hit > 0; --hit) {
                    // the move is recorded before the fold, so the Trail moves along with the chord
                    Tonnetz before = result.walk;
                    result.walk.applyMove(NoteSequence::toTonnetzMove(move), offset);
                    result.trail.record(before, result.walk);
                    result.walk.fold(offset);
                }
            }
        }
    }

    // no step moves, or the step is outside the loop
    result.walk = input.walk;
    result.trail = input.trail;
    return result;
}

} // namespace TonnetzPreview