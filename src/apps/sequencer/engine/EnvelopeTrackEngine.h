#pragma once

#include "TrackEngine.h"

#include "model/Track.h"

// Plays an Envelope Track. Works in milliseconds of system time and ignores the step clock:
// tick() does nothing, reset()/restart() do nothing (Clock::Start also calls reset()).
// Only a real transport Reset (resetTransport()) stops a Run.
class EnvelopeTrackEngine : public TrackEngine {
public:
    typedef EnvelopeTrack::Event Event;

    EnvelopeTrackEngine(Engine &engine, const Model &model, Track &track, const TrackEngine *linkedTrackEngine);

    virtual Track::TrackMode trackMode() const override { return Track::TrackMode::Envelope; }

    virtual void reset() override {}
    virtual void restart() override {}
    virtual TickResult tick(uint32_t tick) override { return NoUpdate; }
    virtual void update(float dt) override;

    virtual void changePattern() override;

    virtual bool activity() const override { return _runActive; }
    virtual bool gateOutput(int index) const override;
    virtual bool unmutedGate() const override;
    virtual float cvOutput(int index) const override;

    // Starts a Run if the track is idle. Ignored during a Run (not queued). Call it from the engine
    // task only; other tasks (UI) use Engine::queueEnvelopeTrigger.
    void trigger() { trigger(nowMs()); }
    // Same, with the Run starting at timeMs (the Engine passes the instant it is playing).
    void trigger(uint32_t timeMs);

    // Engine: plays Segment boundaries up to and including nowMs.
    void advance(uint32_t nowMs);
    // Engine: the time the current Segment ends; false if idle.
    bool nextBoundary(uint32_t &ms) const {
        ms = _segStartMs + _segLengthMs;
        return _runActive;
    }

    // Real transport Reset or project load: stop any Run (no End), restart Play Order, arm Auto Start.
    void resetTransport();

    // state

    bool runActive() const { return _runActive; }
    int runEnvelopeIndex() const { return _runEnvelopeIndex; }
    int segment() const { return _segment; }
    // progress of the current Segment, 0..1
    float segmentProgress() const;

    // testing / diagnostics

    // Pins the random sequence (tests). Without it, each Run start mixes in the time and the
    // CV inputs, so ADC noise makes every boot play a different web.
    void setRng(uint32_t seed) { _rngState = seed ? seed : 0x9e3779b9; _rngPinned = true; }
    uint32_t runsStarted() const { return _runsStarted; }
    uint32_t endsFired() const { return _endsFired; }
    uint32_t runElapsedMs() const { return _runActive ? nowMs() - _runStartMs : 0; }
    // sum of the lengths of all Segments begun so far in the current Run
    uint32_t runDeclaredMs() const { return _runActive ? _runDeclaredMs : 0; }
    // total length of the last Run that reached its End
    uint32_t lastRunDeclaredMs() const { return _lastRunDeclaredMs; }

private:
    uint32_t nowMs() const;
    uint32_t roll();
    void mixEntropy();

    void updateTriggerInput(uint32_t now);
    void beginRun(uint32_t now);
    void beginSegment(int segment, uint32_t startMs);
    void fireEvent(Event event, uint32_t now);

    const EnvelopeTrack::Sequence &sequence() const { return _envelopeTrack.sequence(pattern()); }
    int idleMv() const;
    float levelMv() const;

    const EnvelopeTrack &_envelopeTrack;

    // play order
    uint8_t _orderIndex = 0;
    int8_t _lastPattern = -1;

    // Run state; _run is a snapshot of the Envelope taken when the Run began
    bool _runActive = false;
    EnvelopeTrack::Envelope _run;
    int8_t _runEnvelopeIndex = -1;
    int8_t _segment = 0;
    uint32_t _runStartMs = 0;
    uint32_t _runDeclaredMs = 0;
    uint32_t _segStartMs = 0;
    uint32_t _segLengthMs = 0;

    // low level of the Envelope that played last (valid once a Run has begun)
    bool _hasPlayed = false;
    int16_t _lastLowMv = 0;

    // trigger input
    bool _triggerArmed = false;
    EnvelopeTrack::TriggerInput _lastTriggerInput = EnvelopeTrack::TriggerInput::None;
    bool _autoStartPending = false;

    // Reset: CV falls from _rampFromMv to the low level over ResetRampMs, then Auto Start fires
    bool _rampActive = false;
    uint32_t _rampStartMs = 0;
    float _rampFromMv = 0.f;

    // pulse gate
    bool _pulseActive = false;
    uint32_t _pulseStartMs = 0;

    // diagnostics
    uint32_t _runsStarted = 0;
    uint32_t _endsFired = 0;
    uint32_t _lastRunDeclaredMs = 0;

    uint32_t _rngState;
    bool _rngPinned = false;
};
