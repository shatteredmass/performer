#include "NoteTrackEngine.h"

#include "Engine.h"
#include "Groove.h"
#include "Slide.h"
#include "SequenceUtils.h"

#include "core/Debug.h"
#include "core/utils/Random.h"
#include "core/math/Math.h"

#include "model/Scale.h"

static Random rng;

// evaluate if step gate is active
static bool evalStepGate(const NoteSequence::Step &step, int probabilityBias) {
    int probability = clamp(step.gateProbability() + probabilityBias, -1, NoteSequence::GateProbability::Max);
    return step.gate() && int(rng.nextRange(NoteSequence::GateProbability::Range)) <= probability;
}

// evaluate step condition
static bool evalStepCondition(const NoteSequence::Step &step, int iteration, bool fill, bool &prevCondition) {
    auto condition = step.condition();
    switch (condition) {
    case Types::Condition::Off:                                         return true;
    case Types::Condition::Fill:        prevCondition = fill;           return prevCondition;
    case Types::Condition::NotFill:     prevCondition = !fill;          return prevCondition;
    case Types::Condition::Pre:                                         return prevCondition;
    case Types::Condition::NotPre:                                      return !prevCondition;
    case Types::Condition::First:       prevCondition = iteration == 0; return prevCondition;
    case Types::Condition::NotFirst:    prevCondition = iteration != 0; return prevCondition;
    default:
        int index = int(condition);
        if (index >= int(Types::Condition::Loop) && index < int(Types::Condition::Last)) {
            auto loop = Types::conditionLoop(condition);
            prevCondition = iteration % loop.base == loop.offset;
            if (loop.invert) prevCondition = !prevCondition;
            return prevCondition;
        }
    }
    return true;
}

// evaluate step retrigger count
static int evalStepRetrigger(const NoteSequence::Step &step, int probabilityBias) {
    int probability = clamp(step.retriggerProbability() + probabilityBias, -1, NoteSequence::RetriggerProbability::Max);
    return int(rng.nextRange(NoteSequence::RetriggerProbability::Range)) <= probability ? step.retrigger() + 1 : 1;
}

// evaluate step length
static int evalStepLength(const NoteSequence::Step &step, int lengthBias) {
    int length = NoteSequence::Length::clamp(step.length() + lengthBias) + 1;
    int probability = step.lengthVariationProbability();
    if (int(rng.nextRange(NoteSequence::LengthVariationProbability::Range)) <= probability) {
        int offset = step.lengthVariationRange() == 0 ? 0 : rng.nextRange(std::abs(step.lengthVariationRange()) + 1);
        if (step.lengthVariationRange() < 0) {
            offset = -offset;
        }
        length = clamp(length + offset, 0, NoteSequence::Length::Range);
    }
    return length;
}

// evaluate transposition
static int evalTransposition(const Scale &scale, int octave, int transpose) {
    return octave * scale.notesPerOctave() + transpose;
}

// evaluate note voltage
static float evalStepNote(const NoteSequence::Step &step, int probabilityBias, const Scale &scale, int rootNote, int octave, int transpose, bool useVariation = true) {
    int note = step.note() + evalTransposition(scale, octave, transpose);
    int probability = clamp(step.noteVariationProbability() + probabilityBias, -1, NoteSequence::NoteVariationProbability::Max);
    if (useVariation && int(rng.nextRange(NoteSequence::NoteVariationProbability::Range)) <= probability) {
        int offset = step.noteVariationRange() == 0 ? 0 : rng.nextRange(std::abs(step.noteVariationRange()) + 1);
        if (step.noteVariationRange() < 0) {
            offset = -offset;
        }
        note = NoteSequence::Note::clamp(note + offset);
    }
    return scale.noteToVolts(note) + (scale.isChromatic() ? rootNote : 0) * (1.f / 12.f);
}

void NoteTrackEngine::reset() {
    _freeRelativeTick = 0;
    _sequenceState.reset();
    _prevCondition = false;
    _gateQueue.clear();
    _cvQueue.clear();
    _recordHistory.clear();

    changePattern();

    // a walk advanced by triggers ignores the transport: it keeps its outputs and position
    // through play and reset measure (see resetTransport())
    if (!tonnetzTriggered()) {
        _currentStep = -1;
        _activity = false;
        _gateOutput = false;
        _cvOutput = 0.f;
        _cvOutputTarget = 0.f;
        _slideActive = false;
        _tonnetzExtraOut[0] = _tonnetzExtraOut[1] = 0;

        // return to the start on play, reset and reset measure
        tonnetzRestart();
    }
}

void NoteTrackEngine::restart() {
    _freeRelativeTick = 0;
    _sequenceState.reset();
    _currentStep = -1;
}

TrackEngine::TickResult NoteTrackEngine::tick(uint32_t tick) {
    ASSERT(_sequence != nullptr, "invalid sequence");
    const auto &sequence = *_sequence;
    const auto *linkData = _linkedTrackEngine ? _linkedTrackEngine->linkData() : nullptr;

    if (linkData) {
        _linkData = *linkData;
        _sequenceState = *linkData->sequenceState;

        // follow the leader back to the start
        if (linkData->reset && !tonnetzTriggered()) {
            tonnetzRestart();
        }

        if (linkData->relativeTick % linkData->divisor == 0) {
            recordStep(tick, linkData->divisor);
            triggerStep(tick, linkData->divisor);
        }
    } else {
        uint32_t divisor = sequence.divisor() * (CONFIG_PPQN / CONFIG_SEQUENCE_PPQN);
        uint32_t resetDivisor = sequence.resetMeasure() * _engine.measureDivisor();
        uint32_t relativeTick = resetDivisor == 0 ? tick : tick % resetDivisor;

        // handle reset measure
        bool measureReset = relativeTick == 0;
        if (measureReset) {
            reset();
        }

        // advance sequence
        switch (_noteTrack.playMode()) {
        case Types::PlayMode::Aligned:
            if (relativeTick % divisor == 0) {
                _sequenceState.advanceAligned(relativeTick / divisor, sequence.runMode(), sequence.firstStep(), sequence.lastStep(), rng);
                recordStep(tick, divisor);
                triggerStep(tick, divisor);
            }
            break;
        case Types::PlayMode::Free:
            relativeTick = _freeRelativeTick;
            if (++_freeRelativeTick >= divisor) {
                _freeRelativeTick = 0;
            }
            if (relativeTick == 0) {
                _sequenceState.advanceFree(sequence.runMode(), sequence.firstStep(), sequence.lastStep(), rng);
                recordStep(tick, divisor);
                triggerStep(tick, divisor);
            }
            break;
        case Types::PlayMode::Last:
            break;
        }

        _linkData.divisor = divisor;
        _linkData.relativeTick = relativeTick;
        _linkData.sequenceState = &_sequenceState;
        _linkData.reset = measureReset;
    }

    auto &midiOutputEngine = _engine.midiOutputEngine();

    TickResult result = TickResult::NoUpdate;

    while (!_gateQueue.empty() && tick >= _gateQueue.front().tick) {
        if (!_monitorOverrideActive) {
            result |= TickResult::GateUpdate;
            _activity = _gateQueue.front().gate;
            _gateOutput = (!mute() || fill()) && _activity;
            midiOutputEngine.sendGate(_track.trackIndex(), _gateOutput);
        }
        _gateQueue.pop();

    }

    while (!_cvQueue.empty() && tick >= _cvQueue.front().tick) {
        if (!mute() || _noteTrack.cvUpdateMode() == NoteTrack::CvUpdateMode::Always) {
            if (!_monitorOverrideActive) {
                result |= TickResult::CvUpdate;
                _cvOutputTarget = _cvQueue.front().cv;
                _slideActive = _cvQueue.front().slide;
                _tonnetzExtraOut[0] = _cvQueue.front().extra[0];
                _tonnetzExtraOut[1] = _cvQueue.front().extra[1];
                midiOutputEngine.sendCv(_track.trackIndex(), _cvOutputTarget);
                midiOutputEngine.sendSlide(_track.trackIndex(), _slideActive);
            }
        }
        _cvQueue.pop();
    }

    return result;
}

void NoteTrackEngine::update(float dt) {
    tonnetzSync();
    tonnetzUpdateTrigger();

    bool running = _engine.state().running();
    bool recording = _engine.state().recording();

    const auto &sequence = *_sequence;
    const auto &scale = sequence.selectedScale(_model.project().scale());
    int rootNote = sequence.selectedRootNote(_model.project().rootNote());
    int octave = _noteTrack.octave();
    int transpose = _noteTrack.transpose();

    // enable/disable step recording mode
    if (recording && _model.project().recordMode() == Types::RecordMode::StepRecord) {
        if (!_stepRecorder.enabled()) {
            _stepRecorder.start(sequence);
        }
    } else {
        if (_stepRecorder.enabled()) {
            _stepRecorder.stop();
        }
    }

    // helper to send gate/cv from monitoring to midi output engine
    auto sendToMidiOutputEngine = [this] (bool gate, float cv = 0.f) {
        auto &midiOutputEngine = _engine.midiOutputEngine();
        midiOutputEngine.sendGate(_track.trackIndex(), gate);
        if (gate) {
            midiOutputEngine.sendCv(_track.trackIndex(), cv);
            midiOutputEngine.sendSlide(_track.trackIndex(), false);
        }
    };

    // set monitor override
    auto setOverride = [&] (float cv) {
        _cvOutputTarget = cv;
        _activity = _gateOutput = true;
        _monitorOverrideActive = true;
        // pass through to midi engine
        sendToMidiOutputEngine(true, cv);
    };

    // clear monitor override
    auto clearOverride = [&] () {
        if (_monitorOverrideActive) {
            _activity = _gateOutput = false;
            _monitorOverrideActive = false;
            sendToMidiOutputEngine(false);
        }
    };

    // check for step monitoring
    bool stepMonitoring = (!running && _monitorStepIndex >= 0);

    // check for live monitoring
    auto monitorMode = _model.project().monitorMode();
    bool liveMonitoring =
        (monitorMode == Types::MonitorMode::Always) ||
        (monitorMode == Types::MonitorMode::Stopped && !running);

    if (stepMonitoring && sequence.isTonnetz()) {
        // holding a step plays the current note and makes no move; a walk advanced by triggers is
        // already playing it, and holding a step to edit its move leaves the outputs alone
        if (!tonnetzTriggered()) {
            setOverride(tonnetzVolts(_tonnetz.movedRole()));
        } else {
            clearOverride();
        }
    } else if (stepMonitoring) {
        const auto &step = sequence.step(_monitorStepIndex);
        setOverride(evalStepNote(step, 0, scale, rootNote, octave, transpose, false));
    } else if (liveMonitoring && _recordHistory.isNoteActive()) {
        int note = noteFromMidiNote(_recordHistory.activeNote()) + evalTransposition(scale, octave, transpose);
        setOverride(scale.noteToVolts(note) + (scale.isChromatic() ? rootNote : 0) * (1.f / 12.f));
    } else {
        clearOverride();
    }

    if (_slideActive && _noteTrack.slideTime() > 0) {
        _cvOutput = Slide::applySlide(_cvOutput, _cvOutputTarget, _noteTrack.slideTime(), dt);
    } else {
        _cvOutput = _cvOutputTarget;
    }
}

void NoteTrackEngine::changePattern() {
    auto *prevSequence = _sequence;
    _sequence = &_noteTrack.sequence(pattern());
    _fillSequence = &_noteTrack.sequence(std::min(pattern() + 1, CONFIG_PATTERN_COUNT - 1));

    // changePattern() also runs from reset(): only a different sequence returns to the start
    if (_sequence != prevSequence) {
        tonnetzRestart();
    }
}

void NoteTrackEngine::monitorMidi(uint32_t tick, const MidiMessage &message) {
    _recordHistory.write(tick, message);

    if (_engine.recording() && _model.project().recordMode() == Types::RecordMode::StepRecord) {
        _stepRecorder.process(message, *_sequence, [this] (int midiNote) { return noteFromMidiNote(midiNote); });
    }
}

void NoteTrackEngine::clearMidiMonitoring() {
    _recordHistory.clear();
}

void NoteTrackEngine::setMonitorStep(int index) {
    _monitorStepIndex = (index >= 0 && index < CONFIG_STEP_COUNT) ? index : -1;

    // in step record mode, select step to start recording recording from
    if (_engine.recording() && _model.project().recordMode() == Types::RecordMode::StepRecord &&
        index >= _sequence->firstStep() && index <= _sequence->lastStep()) {
        _stepRecorder.setStepIndex(index);
    }
}

void NoteTrackEngine::triggerStep(uint32_t tick, uint32_t divisor) {
    tonnetzSync();
    // a walk advanced by triggers ignores the sequence's steps and gates
    if (tonnetzTriggered()) {
        return;
    }

    int octave = _noteTrack.octave();
    int transpose = _noteTrack.transpose();
    int rotate = _noteTrack.rotate();
    bool fillStep = fill() && (rng.nextRange(100) < uint32_t(fillAmount()));
    bool useFillGates = fillStep && _noteTrack.fillMode() == NoteTrack::FillMode::Gates;
    bool useFillSequence = fillStep && _noteTrack.fillMode() == NoteTrack::FillMode::NextPattern;
    bool useFillCondition = fillStep && _noteTrack.fillMode() == NoteTrack::FillMode::Condition;

    const auto &sequence = *_sequence;
    const auto &evalSequence = useFillSequence ? *_fillSequence : *_sequence;
    _currentStep = SequenceUtils::rotateStep(_sequenceState.step(), sequence.firstStep(), sequence.lastStep(), rotate);
    const auto &step = evalSequence.step(_currentStep);

    bool tonnetz = sequence.isTonnetz();
    // moves always come from the current pattern, read once per step
    auto tonnetzMove = sequence.step(_currentStep).tonnetzMove();

    // in Tonnetz mode every hit that plays makes the step's moves and queues its note with its
    // own tick; Random and CV are read once, at the first hit, and the ratchets repeat them
    NoteSequence::StepMove tonnetzPlanned[NoteSequence::TonnetzDistanceMax];
    int tonnetzPlannedCount = -1;
    auto queueTonnetzNote = [&] (uint32_t hitTick) {
        if (tonnetzPlannedCount < 0) {
            tonnetzPlannedCount = tonnetzPlan(tonnetzMove, tonnetzPlanned);
        }
        tonnetzApply(tonnetzPlanned, tonnetzPlannedCount);
        tonnetzAssignExtras();
        _cvQueue.push({ hitTick, tonnetzVolts(_tonnetz.movedRole()), step.slide(), { _tonnetzExtraNext[0], _tonnetzExtraNext[1] } });
    };

    uint32_t gateOffset = (divisor * step.gateOffset()) / (NoteSequence::GateOffset::Max + 1);

    bool stepGate = evalStepGate(step, _noteTrack.gateProbabilityBias()) || useFillGates;
    if (stepGate) {
        stepGate = evalStepCondition(step, _sequenceState.iteration(), useFillCondition, _prevCondition);
    }

    if (stepGate) {
        uint32_t stepLength = (divisor * evalStepLength(step, _noteTrack.lengthBias())) / NoteSequence::Length::Range;
        int stepRetrigger = evalStepRetrigger(step, _noteTrack.retriggerProbabilityBias());
        if (stepRetrigger > 1) {
            uint32_t retriggerLength = divisor / stepRetrigger;
            int hits = SequenceUtils::ratchetHits(stepRetrigger, divisor, stepLength);
            for (int hit = 0; hit < hits; ++hit) {
                uint32_t retriggerOffset = hit * retriggerLength;
                _gateQueue.pushReplace({ Groove::applySwing(tick + gateOffset + retriggerOffset, swing()), true });
                _gateQueue.pushReplace({ Groove::applySwing(tick + gateOffset + retriggerOffset + retriggerLength / 2, swing()), false });
                if (tonnetz) {
                    queueTonnetzNote(Groove::applySwing(tick + gateOffset + retriggerOffset, swing()));
                }
            }
        } else {
            _gateQueue.pushReplace({ Groove::applySwing(tick + gateOffset, swing()), true });
            _gateQueue.pushReplace({ Groove::applySwing(tick + gateOffset + stepLength, swing()), false });
            if (tonnetz) {
                queueTonnetzNote(Groove::applySwing(tick + gateOffset, swing()));
            }
        }
    }

    // Tonnetz mode ignores note, scale, note variation and CV update mode
    if (tonnetz) {
        return;
    }

    if (stepGate || _noteTrack.cvUpdateMode() == NoteTrack::CvUpdateMode::Always) {
        const auto &scale = evalSequence.selectedScale(_model.project().scale());
        int rootNote = evalSequence.selectedRootNote(_model.project().rootNote());
        _cvQueue.push({ Groove::applySwing(tick + gateOffset, swing()), evalStepNote(step, _noteTrack.noteProbabilityBias(), scale, rootNote, octave, transpose), step.slide() });
    }
}

void NoteTrackEngine::recordStep(uint32_t tick, uint32_t divisor) {
    if (!_engine.state().recording() || _model.project().recordMode() == Types::RecordMode::StepRecord || _sequenceState.prevStep() < 0) {
        return;
    }

    bool stepWritten = false;

    auto writeStep = [this, divisor, &stepWritten] (int stepIndex, int note, int lengthTicks) {
        auto &step = _sequence->step(stepIndex);
        int length = (lengthTicks * NoteSequence::Length::Range) / divisor;

        step.setGate(true);
        step.setGateProbability(NoteSequence::GateProbability::Max);
        step.setRetrigger(0);
        step.setRetriggerProbability(NoteSequence::RetriggerProbability::Max);
        step.setLength(length);
        step.setLengthVariationRange(0);
        step.setLengthVariationProbability(NoteSequence::LengthVariationProbability::Max);
        step.setNote(noteFromMidiNote(note));
        step.setNoteVariationRange(0);
        step.setNoteVariationProbability(NoteSequence::NoteVariationProbability::Max);
        step.setCondition(Types::Condition::Off);

        stepWritten = true;
    };

    auto clearStep = [this] (int stepIndex) {
        auto &step = _sequence->step(stepIndex);

        step.clear();
    };

    uint32_t stepStart = tick - divisor;
    uint32_t stepEnd = tick;
    uint32_t margin = divisor / 2;

    for (size_t i = 0; i < _recordHistory.size(); ++i) {
        if (_recordHistory[i].type != RecordHistory::Type::NoteOn) {
            continue;
        }

        int note = _recordHistory[i].note;
        uint32_t noteStart = _recordHistory[i].tick;
        uint32_t noteEnd = i + 1 < _recordHistory.size() ? _recordHistory[i + 1].tick : tick;

        if (noteStart >= stepStart - margin && noteStart < stepStart + margin) {
            // note on during step start phase
            if (noteEnd >= stepEnd) {
                // note hold during step
                int length = std::min(noteEnd, stepEnd) - stepStart;
                writeStep(_sequenceState.prevStep(), note, length);
            } else {
                // note released during step
                int length = noteEnd - noteStart;
                writeStep(_sequenceState.prevStep(), note, length);
            }
        } else if (noteStart < stepStart && noteEnd > stepStart) {
            // note on during previous step
            int length = std::min(noteEnd, stepEnd) - stepStart;
            writeStep(_sequenceState.prevStep(), note, length);
        }
    }

    if (isSelected() && !stepWritten && _model.project().recordMode() == Types::RecordMode::Overwrite) {
        clearStep(_sequenceState.prevStep());
    }
}

int NoteTrackEngine::noteFromMidiNote(uint8_t midiNote) const {
    const auto &scale = _sequence->selectedScale(_model.project().scale());
    int rootNote = _sequence->selectedRootNote(_model.project().rootNote());

    if (scale.isChromatic()) {
        return scale.noteFromVolts((midiNote - 60 - rootNote) * (1.f / 12.f));
    } else {
        return scale.noteFromVolts((midiNote - 60) * (1.f / 12.f));
    }
}

//----------------------------------------
// Tonnetz
//----------------------------------------

void NoteTrackEngine::tonnetzRestart() {
    if (!_sequence) {
        return;
    }
    const auto &sequence = *_sequence;
    _tonnetz.reset(sequence.tonnetzGrid(), sequence.tonnetzStartChord());
    _tonnetzTrail.clear();
    _tonnetzStartChord = sequence.tonnetzStartChord();
    _tonnetzActive = sequence.isTonnetz();
    _tonnetzStepState.reset();
    _tonnetzPrevCv = 0.f;
    _tonnetzExtraNext[0] = _tonnetzExtraNext[1] = NoExtra;
    ++_tonnetzRestartCount;
}

// Switching into Tonnetz mode, or changing the grid or start chord, returns to the start.
// A root, octave or transpose change that pushes the chord past +-5 V folds it back by octaves.
void NoteTrackEngine::tonnetzSync() {
    const auto &sequence = *_sequence;
    bool active = sequence.isTonnetz();
    if (active && (!_tonnetzActive || _tonnetz.grid() != sequence.tonnetzGrid() || _tonnetzStartChord != sequence.tonnetzStartChord())) {
        tonnetzRestart();
    }
    _tonnetzActive = active;
    _tonnetz.fold(tonnetzOffset());
}

// The active sequence's grid is the walk's (see tonnetzSync()).
Tonnetz::Offset NoteTrackEngine::tonnetzOffset(const NoteSequence &sequence) const {
    int rootNote = sequence.selectedRootNote(_model.project().rootNote());
    auto grid = &sequence == _sequence ? _tonnetz.grid() : sequence.tonnetzGrid();
    return Tonnetz::makeOffset(grid, rootNote, sequence.tonnetzHomeOctave() - 4 + _noteTrack.octave(),
        _noteTrack.transpose(), sequence.tonnetzRangeDown(), sequence.tonnetzRangeUp());
}

float NoteTrackEngine::tonnetzVolts(int role) const {
    return _tonnetz.outputSemitones(role, tonnetzOffset()) * (1.f / 12.f);
}

// A number from 0 to range - 1. Random::nextRange() can return range itself.
static int randomBelow(int range) {
    return std::min(int(rng.nextRange(range)), range - 1);
}

int NoteTrackEngine::tonnetzPlan(NoteSequence::StepMove stepMove, NoteSequence::StepMove *plan) {
    const auto &sequence = *_sequence;
    // a step programmed Home sends the walk back to the home chord, whatever the move source:
    // it overrides Random and CV as well as Steps
    if (stepMove == NoteSequence::StepMove::Home) {
        plan[0] = NoteSequence::StepMove::Home;
        return 1;
    }
    switch (sequence.tonnetzMoveSource()) {
    case NoteSequence::TonnetzMoveSource::Steps:
        plan[0] = stepMove;
        return 1;
    case NoteSequence::TonnetzMoveSource::Random: {
        // 1 to Distance moves, each count equally likely. Each move is a weighted pick among
        // P, L, R by the sequence's weightings (a sum of 0 is uniform), restricted to the moves
        // that stay in range so the walk turns at the octave limits instead of repeating notes.
        // If no move is allowed, pick uniformly among all three.
        int count = 1 + randomBelow(sequence.tonnetzDistance());
        auto offset = tonnetzOffset();
        Tonnetz walk = _tonnetz;
        static const NoteSequence::StepMove options[3] = { NoteSequence::StepMove::P, NoteSequence::StepMove::L, NoteSequence::StepMove::R };
        int weight[3] = { sequence.tonnetzWeightP(), sequence.tonnetzWeightL(), sequence.tonnetzWeightR() };
        for (int i = 0; i < count; ++i) {
            int allowed[3];
            int allowedCount = 0;
            for (int j = 0; j < 3; ++j) {
                if (walk.canMove(NoteSequence::toTonnetzMove(options[j]), offset)) {
                    allowed[allowedCount++] = j;
                }
            }
            int chosen;
            if (allowedCount == 0) {
                chosen = randomBelow(3);
            } else {
                int total = 0;
                for (int j = 0; j < allowedCount; ++j) {
                    total += weight[allowed[j]];
                }
                if (total == 0) {
                    chosen = allowed[randomBelow(allowedCount)];
                } else {
                    int pick = randomBelow(total);
                    chosen = allowed[allowedCount - 1];
                    for (int j = 0; j < allowedCount; ++j) {
                        if (pick < weight[allowed[j]]) {
                            chosen = allowed[j];
                            break;
                        }
                        pick -= weight[allowed[j]];
                    }
                }
            }
            plan[i] = options[chosen];
            walk.applyMove(NoteSequence::toTonnetzMove(plan[i]), offset);
        }
        return count;
    }
    default:
        plan[0] = tonnetzCvMove();
        return 1;
    }
}

// A None move makes no move: the gate fires and the current note repeats, and nothing joins the
// Trail. In a range too narrow for the chord, the moves can let it fit an octave away: fold
// before the note is played, so the note heard and the extra jacks come from the folded chord.
// A refused move (at the edge) changes nothing: the last note repeats.
void NoteTrackEngine::tonnetzApply(const NoteSequence::StepMove *plan, int count) {
    auto offset = tonnetzOffset();
    // Home starts over: reset the walk to the home chord and clear the Trail. It always arrives
    // as a single-move plan (tonnetzPlan() returns it on its own), so handle it up front.
    if (count == 1 && plan[0] == NoteSequence::StepMove::Home) {
        const auto &sequence = *_sequence;
        _tonnetz.reset(sequence.tonnetzGrid(), sequence.tonnetzStartChord());
        _tonnetz.fold(offset);
        _tonnetzTrail.clear();
        ++_tonnetzMoveCount;
        return;
    }
    Tonnetz before = _tonnetz;
    int applied = 0;
    for (int n = 0; n < count; ++n) {
        if (plan[n] == NoteSequence::StepMove::None) {
            continue;
        }
        _tonnetz.applyMove(NoteSequence::toTonnetzMove(plan[n]), offset);
        ++applied;
    }
    _tonnetzTrail.record(before, _tonnetz);
    _tonnetz.fold(offset);
    _tonnetzMoveCount += applied;
}

float NoteTrackEngine::tonnetzCvVolts() const {
    auto source = _sequence->tonnetzMoveSource();
    return source <= NoteSequence::TonnetzMoveSource::CvIn4 ?
        _engine.cvInput().channel(int(source) - int(NoteSequence::TonnetzMoveSource::CvIn1)) :
        _engine.cvOutput().channel(int(source) - int(NoteSequence::TonnetzMoveSource::CvOut1));
}

// Level: buffer centred on 0 V; split on either side, never clamped. Above +buffer is the
// positive side (R the most positive end), below -buffer the negative side (P the most negative);
// inside the buffer is None. When |split| <= buffer the L region collapses.
// Slope: rising since the previous reading is P, falling is R, equal is None.
NoteSequence::StepMove NoteTrackEngine::tonnetzCvMoveFrom(float prevCv) const {
    const auto &sequence = *_sequence;
    float volts = tonnetzCvVolts();
    if (sequence.tonnetzCvRead() == NoteSequence::TonnetzCvRead::Level) {
        float buffer = sequence.tonnetzBufferVolts();
        float split = sequence.tonnetzSplitVolts();
        if (volts > buffer) {
            // positive side: R is the most positive end
            return split > buffer ? (volts > split ? NoteSequence::StepMove::R : NoteSequence::StepMove::L)
                                  : NoteSequence::StepMove::R;
        } else if (volts < -buffer) {
            // negative side: P is the most negative end
            return split < -buffer ? (volts < split ? NoteSequence::StepMove::P : NoteSequence::StepMove::L)
                                   : NoteSequence::StepMove::P;
        }
        return NoteSequence::StepMove::None;   // the buffer: the walk rests
    }
    return volts > prevCv ? NoteSequence::StepMove::P :
        volts < prevCv ? NoteSequence::StepMove::R : NoteSequence::StepMove::None;
}

NoteSequence::StepMove NoteTrackEngine::tonnetzCvMoveNow() const {
    return tonnetzCvMoveFrom(_tonnetzPrevCv);
}

// Slope compares with the reading at the previous gate: keep this one for the next.
NoteSequence::StepMove NoteTrackEngine::tonnetzCvMove() {
    auto move = tonnetzCvMoveNow();
    _tonnetzPrevCv = tonnetzCvVolts();
    return move;
}

TonnetzPreview::Result NoteTrackEngine::tonnetzPreview(const NoteSequence &sequence, int step) const {
    TonnetzPreview::Input input;
    input.offset = tonnetzOffset(sequence);
    input.sequence = &sequence;
    input.rotate = _noteTrack.rotate();
    input.lengthBias = _noteTrack.lengthBias();
    input.divisor = sequence.divisor() * (CONFIG_PPQN / CONFIG_SEQUENCE_PPQN);
    input.triggerAdvance = sequence.isTonnetz() && sequence.tonnetzAdvance() != NoteSequence::TonnetzAdvance::Sequence;
    input.target = step;
    if (&sequence == _sequence) {
        // the walk as the engine holds it: a stop with Play has already returned it to the start,
        // and a pause keeps it where Continue resumes
        input.walk = _tonnetz;
        input.trail = _tonnetzTrail;
        input.state = input.triggerAdvance ? _tonnetzStepState : _sequenceState;
        input.cvMove = tonnetzCvMoveNow();
    } else {
        // a pattern change returns the walk to the start, and the steps too for triggers;
        // gates keep the steps going
        input.walk.reset(sequence.tonnetzGrid(), sequence.tonnetzStartChord());
        input.walk.fold(input.offset);
        if (input.triggerAdvance) {
            input.state.reset();
        } else {
            input.state = _sequenceState;
        }
        input.cvMove = tonnetzCvMoveFrom(0.f);
    }
    return TonnetzPreview::compute(input);
}

bool NoteTrackEngine::tonnetzTriggered() const {
    return _sequence->isTonnetz() && _sequence->tonnetzAdvance() != NoteSequence::TonnetzAdvance::Sequence;
}

// The trigger source: a CV input (high above 1 V, low again below 0.9 V) or another track's gate,
// muted or not.
bool NoteTrackEngine::tonnetzAdvanceLevel() const {
    auto advance = _sequence->tonnetzAdvance();
    if (advance == NoteSequence::TonnetzAdvance::Sequence) {
        return false;
    }
    if (advance <= NoteSequence::TonnetzAdvance::CvIn4) {
        float volts = _engine.cvInput().channel(int(advance) - int(NoteSequence::TonnetzAdvance::CvIn1));
        return volts > (_tonnetzAdvanceHigh ? 0.9f : 1.f);
    }
    int trackIndex = int(advance) - int(NoteSequence::TonnetzAdvance::Track1);
    if (trackIndex == _track.trackIndex()) {
        return false;
    }
    return _engine.trackEngine(trackIndex).unmutedGate();
}

// Trigger advance runs every pass, with or without the transport: each rising edge makes the
// moves, and the gate stays high until the trigger falls. A source that is already high when it
// is chosen (or its sequence becomes active) neither moves nor opens the gate.
void NoteTrackEngine::tonnetzUpdateTrigger() {
    // follow the source even when not in use, and take a new source's level as it is:
    // switching to a source that is already high is no trigger
    bool high = tonnetzAdvanceLevel();
    bool rose = high && !_tonnetzAdvanceHigh && _sequence->tonnetzAdvance() == _tonnetzAdvanceSource;
    _tonnetzAdvanceHigh = high;
    _tonnetzAdvanceSource = _sequence->tonnetzAdvance();
    bool wasLatched = _tonnetzGateLatched;
    // the latch lasts only while triggers advance the walk: coming back to trigger mode during a
    // held trigger opens nothing
    _tonnetzGateLatched = high && tonnetzTriggered() && (_tonnetzGateLatched || rose);

    auto &midiOutputEngine = _engine.midiOutputEngine();

    if (!tonnetzTriggered()) {
        // hand the gate back to the sequence
        if (_tonnetzGateFollows) {
            _tonnetzGateFollows = false;
            if (!_monitorOverrideActive) {
                _activity = _gateOutput = false;
                midiOutputEngine.sendGate(_track.trackIndex(), false);
            }
        }
        return;
    }
    // taking over from the sequence: drop its queued gates and notes
    bool takeOver = !_tonnetzGateFollows;
    if (takeOver) {
        _gateQueue.clear();
        _cvQueue.clear();
    }
    _tonnetzGateFollows = true;

    if (rose) {
        const auto &sequence = *_sequence;
        auto stepMove = NoteSequence::StepMove::None;
        bool slide = false;
        if (sequence.tonnetzMoveSource() == NoteSequence::TonnetzMoveSource::Steps) {
            // its own step pointer, honouring run mode; every trigger plays the step's move,
            // whatever the step's gate
            _tonnetzStepState.advanceFree(sequence.runMode(), sequence.firstStep(), sequence.lastStep(), rng);
            _currentStep = SequenceUtils::rotateStep(_tonnetzStepState.step(), sequence.firstStep(), sequence.lastStep(), _noteTrack.rotate());
            const auto &step = sequence.step(_currentStep);
            stepMove = step.tonnetzMove();
            slide = step.slide();
        }
        NoteSequence::StepMove plan[NoteSequence::TonnetzDistanceMax];
        tonnetzApply(plan, tonnetzPlan(stepMove, plan));
        tonnetzAssignExtras();

        if (!_monitorOverrideActive && (!mute() || _noteTrack.cvUpdateMode() == NoteTrack::CvUpdateMode::Always)) {
            _cvOutputTarget = tonnetzVolts(_tonnetz.movedRole());
            _slideActive = slide;
            _tonnetzExtraOut[0] = _tonnetzExtraNext[0];
            _tonnetzExtraOut[1] = _tonnetzExtraNext[1];
            midiOutputEngine.sendCv(_track.trackIndex(), _cvOutputTarget);
            midiOutputEngine.sendSlide(_track.trackIndex(), _slideActive);
        }
    }

    // like sequence gates, the gate changes only when the trigger opens or closes:
    // unmuting during a held trigger does not open it
    if (!_monitorOverrideActive && (_tonnetzGateLatched != wasLatched || takeOver)) {
        _activity = _tonnetzGateLatched;
        _gateOutput = (!mute() || fill()) && _tonnetzGateLatched;
        midiOutputEngine.sendGate(_track.trackIndex(), _gateOutput);
    }
}

void NoteTrackEngine::resetTransport() {
    if (tonnetzTriggered()) {
        tonnetzRestart();
    }
}

// The two notes besides the moved one, for extra CV jacks. A jack keeps its note while it is
// still one of the two, otherwise it takes the one that is missing; if both change (or after a
// restart), Extra 1 takes the lower.
void NoteTrackEngine::tonnetzAssignExtras() {
    auto offset = tonnetzOffset();
    int others[2];
    int count = 0;
    for (int role = 0; role < 3; ++role) {
        if (role != _tonnetz.movedRole()) {
            others[count++] = _tonnetz.outputSemitones(role, offset);
        }
    }
    auto &extra = _tonnetzExtraNext;
    bool keep0 = extra[0] == others[0] || extra[0] == others[1];
    bool keep1 = extra[1] == others[0] || extra[1] == others[1];
    if (keep0 && keep1 && extra[0] != extra[1]) {
        return;
    }
    if (keep0) {
        extra[1] = extra[0] == others[0] ? others[1] : others[0];
    } else if (keep1) {
        extra[0] = extra[1] == others[0] ? others[1] : others[0];
    } else {
        extra[0] = std::min(others[0], others[1]);
        extra[1] = std::max(others[0], others[1]);
    }
}

// Index of the track's own-numbered jack among its CV jacks (numbered from the lowest up),
// or 0 (its lowest) if it does not have that jack.
int NoteTrackEngine::tonnetzOwnJack() const {
    int trackIndex = _track.trackIndex();
    const auto &tracks = _model.project().cvOutputTracks();
    if (tracks[trackIndex] != trackIndex) {
        return 0;
    }
    int index = 0;
    for (int channel = 0; channel < trackIndex; ++channel) {
        index += tracks[channel] == trackIndex ? 1 : 0;
    }
    return index;
}

// In Tonnetz mode the own jack plays the moved note, the next two jacks the other two notes,
// and any further jacks repeat the moved note.
float NoteTrackEngine::cvOutput(int index) const {
    if (!_sequence->isTonnetz()) {
        return _cvOutput;
    }
    int own = tonnetzOwnJack();
    if (index == own) {
        return _cvOutput;
    }
    int extra = index < own ? index : index - 1;
    return extra < 2 ? _tonnetzExtraOut[extra] * (1.f / 12.f) : _cvOutput;
}
