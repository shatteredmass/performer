#pragma once

#include "TrackEngine.h"
#include "SequenceState.h"
#include "SortedQueue.h"
#include "Groove.h"
#include "RecordHistory.h"
#include "StepRecorder.h"
#include "TonnetzPreview.h"

#include "model/TonnetzTrail.h"

class NoteTrackEngine : public TrackEngine {
public:
    NoteTrackEngine(Engine &engine, const Model &model, Track &track, const TrackEngine *linkedTrackEngine) :
        TrackEngine(engine, model, track, linkedTrackEngine),
        _noteTrack(track.noteTrack())
    {
        reset();
    }

    virtual Track::TrackMode trackMode() const override { return Track::TrackMode::Note; }

    virtual void reset() override;
    virtual void restart() override;
    virtual TickResult tick(uint32_t tick) override;
    virtual void update(float dt) override;

    virtual void changePattern() override;

    virtual void monitorMidi(uint32_t tick, const MidiMessage &message) override;
    virtual void clearMidiMonitoring() override;

    virtual const TrackLinkData *linkData() const override { return &_linkData; }

    virtual bool activity() const override { return _activity; }
    virtual bool gateOutput(int index) const override { return _gateOutput; }
    virtual bool unmutedGate() const override { return _activity; }
    virtual float cvOutput(int index) const override;
    virtual float sequenceProgress() const override {
        return _currentStep < 0 ? 0.f : float(_currentStep - _sequence->firstStep()) / (_sequence->lastStep() - _sequence->firstStep());
    }

    const NoteSequence &sequence() const { return *_sequence; }
    bool isActiveSequence(const NoteSequence &sequence) const { return &sequence == _sequence; }

    int currentStep() const { return _currentStep; }
    int currentRecordStep() const { return _stepRecorder.stepIndex(); }

    void setMonitorStep(int index);

    // Transport Reset (not Play) and project load: a walk advanced by triggers
    // returns to the start only here and on a pattern change.
    void resetTransport();

    // Tonnetz walk of the active sequence. Only meaningful while the active
    // sequence is in Tonnetz mode.
    const Tonnetz &tonnetz() const { return _tonnetz; }
    // Counts every move asked for, refused ones included.
    uint32_t tonnetzMoveCount() const { return _tonnetzMoveCount; }
    // Counts every return to the start chord.
    uint32_t tonnetzRestartCount() const { return _tonnetzRestartCount; }
    // Root, octave and transpose of the active sequence, for Tonnetz::outputSemitones().
    Tonnetz::Offset tonnetzOffset() const { return tonnetzOffset(*_sequence); }
    Tonnetz::Offset tonnetzOffset(const NoteSequence &sequence) const;
    // The spots played before the current one, cleared on every return to the start chord.
    const TonnetzTrail &tonnetzTrail() const { return _tonnetzTrail; }
    // The Walk View's picture of the walk: Live (step -1) shows the walk now and the Next Notes
    // of the next step that moves; a step shows the walk as it will be when that step next plays.
    // Stopped, a walk advanced by gates starts from the start chord, as Play will, and so does a
    // sequence of the track that isn't playing, as a pattern change will.
    TonnetzPreview::Result tonnetzPreview(int step = -1) const { return tonnetzPreview(*_sequence, step); }
    TonnetzPreview::Result tonnetzPreview(const NoteSequence &sequence, int step = -1) const;

private:
    void triggerStep(uint32_t tick, uint32_t divisor);
    void recordStep(uint32_t tick, uint32_t divisor);
    int noteFromMidiNote(uint8_t midiNote) const;

    // Tonnetz
    void tonnetzRestart();
    void tonnetzSync();
    float tonnetzVolts(int role) const;
    // the moves one gate or trigger makes: up to TonnetzDistanceMax
    int tonnetzPlan(Tonnetz::Direction stepDirection, Tonnetz::Direction *plan);
    void tonnetzApply(const Tonnetz::Direction *plan, int count);
    // reads a CV direction source and, for Slope, keeps the reading for the next gate
    Tonnetz::Direction tonnetzCvDirection();
    // the direction a CV direction source gives now, without keeping the reading
    Tonnetz::Direction tonnetzCvDirectionNow() const;
    Tonnetz::Direction tonnetzCvDirectionFrom(float prevCv, Tonnetz::Direction prevSlope) const;
    float tonnetzCvVolts() const;
    bool tonnetzTriggered() const;
    bool tonnetzAdvanceLevel() const;
    void tonnetzUpdateTrigger();
    void tonnetzAssignExtras();
    int tonnetzOwnJack() const;

    bool fill() const {
        return (_noteTrack.fillMuted() || !TrackEngine::mute()) ? TrackEngine::fill() : false;
    }

    NoteTrack &_noteTrack;

    TrackLinkData _linkData;

    NoteSequence *_sequence = nullptr;
    const NoteSequence *_fillSequence;

    uint32_t _freeRelativeTick;
    SequenceState _sequenceState;
    int _currentStep;
    bool _prevCondition;

    int _monitorStepIndex = -1;

    RecordHistory _recordHistory;
    bool _monitorOverrideActive = false;
    StepRecorder _stepRecorder;

    bool _activity;
    bool _gateOutput;
    float _cvOutput;
    float _cvOutputTarget;
    bool _slideActive;

    Tonnetz _tonnetz;
    TonnetzTrail _tonnetzTrail;
    uint32_t _tonnetzMoveCount = 0;
    uint32_t _tonnetzRestartCount = 0;
    Tonnetz::StartChord _tonnetzStartChord = Tonnetz::StartChord::Major;
    bool _tonnetzActive = false;
    // trigger advance: the source level, whether this track's gate follows it,
    // and the step pointer used by Direction = Steps
    bool _tonnetzAdvanceHigh = false;
    bool _tonnetzGateLatched = false;   // high from a trigger that moved until the source falls
    NoteSequence::TonnetzAdvance _tonnetzAdvanceSource = NoteSequence::TonnetzAdvance::Sequence;
    bool _tonnetzGateFollows = false;
    SequenceState _tonnetzStepState;
    // CV Read = Slope: the reading and direction at the previous gate
    float _tonnetzPrevCv = 0.f;
    Tonnetz::Direction _tonnetzPrevSlope = Tonnetz::Direction::Plus;
    // the other two notes for extra CV jacks, in semitones from 0 V: as assigned to the
    // latest queued note, and as being output
    int8_t _tonnetzExtraNext[2] = { NoExtra, NoExtra };
    int8_t _tonnetzExtraOut[2] = { 0, 0 };
    static constexpr int8_t NoExtra = -128;

    struct Gate {
        uint32_t tick;
        bool gate;
    };

    struct GateCompare {
        bool operator()(const Gate &a, const Gate &b) {
            return a.tick < b.tick;
        }
    };

    SortedQueue<Gate, 16, GateCompare> _gateQueue;

    struct Cv {
        uint32_t tick;
        float cv;
        bool slide;
        int8_t extra[2];    // Tonnetz: the other two notes, in semitones (in the padding)
    };

    struct CvCompare {
        bool operator()(const Cv &a, const Cv &b) {
            return a.tick < b.tick;
        }
    };

    SortedQueue<Cv, 16, CvCompare> _cvQueue;
};
