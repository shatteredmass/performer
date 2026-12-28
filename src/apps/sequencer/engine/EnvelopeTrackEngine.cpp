#include "EnvelopeTrackEngine.h"

#include "Engine.h"

#include "core/math/Math.h"

#include "os/os.h"

#include <cstring>

typedef EnvelopeTrack::Envelope Envelope;

static constexpr uint32_t PulseMs = 10;
static constexpr uint32_t ResetRampMs = 10;
static constexpr int ChanceScale = 100 * EnvelopeTrack::ChanceMax; // chance in units of 1/1600

EnvelopeTrackEngine::EnvelopeTrackEngine(Engine &engine, const Model &model, Track &track, const TrackEngine *linkedTrackEngine) :
    TrackEngine(engine, model, track, linkedTrackEngine),
    _envelopeTrack(track.envelopeTrack())
{
    _rngState = 0x9e3779b9u * uint32_t(track.trackIndex() + 1);
    _lastPattern = pattern();
}

void EnvelopeTrackEngine::update(float dt) {
    // the pass's time, the same for every track and the Trigger queue (see Engine::passMs)
    uint32_t now = _engine.passMs();

    if (_rampActive && now - _rampStartMs >= ResetRampMs) {
        _rampActive = false;
    }

    advance(now);

    // Triggers from the CV input and Auto Start come after the boundaries, so a Run that ended
    // in this pass is idle and a Trigger in the same instant starts the next Run (SPEC 4.1)
    updateTriggerInput(now);

    // after Reset, Auto Start waits for the CV to finish falling
    if (_autoStartPending && !_rampActive) {
        _autoStartPending = false;
        trigger(now);
    }

    if (_pulseActive && now - _pulseStartMs >= PulseMs) {
        _pulseActive = false;
    }
}

void EnvelopeTrackEngine::advance(uint32_t now) {
    // advance through Segment boundaries up to now; each Segment starts exactly where the last
    // one ended, so lengths don't drift
    while (_runActive) {
        uint32_t boundary = _segStartMs + _segLengthMs;
        if (int32_t(now - boundary) < 0) {
            break;
        }
        switch (_segment) {
        case Envelope::Rise:
            fireEvent(Event::Peak, boundary);
            beginSegment(Envelope::Top, boundary);
            break;
        case Envelope::Top:
            fireEvent(Event::Release, boundary);
            beginSegment(Envelope::Fall, boundary);
            break;
        case Envelope::Fall:
            // become idle before End fires, so End -> own track starts a new Run
            _runActive = false;
            ++_endsFired;
            _lastRunDeclaredMs = _runDeclaredMs;
            fireEvent(Event::End, boundary);
            break;
        }
    }
}

void EnvelopeTrackEngine::changePattern() {
    // the engine calls this on any mute/pattern request, so check the pattern really changed
    if (pattern() != _lastPattern) {
        _lastPattern = pattern();
        _orderIndex = 0;
    }
}

bool EnvelopeTrackEngine::gateOutput(int index) const {
    return !mute() && unmutedGate();
}

bool EnvelopeTrackEngine::unmutedGate() const {
    switch (_envelopeTrack.gateMode()) {
    case EnvelopeTrack::GateMode::Busy:
        return _runActive;
    case EnvelopeTrack::GateMode::Top:
        return _runActive && _segment == Envelope::Top;
    case EnvelopeTrack::GateMode::Pulse:
        return _pulseActive && nowMs() - _pulseStartMs < PulseMs;
    case EnvelopeTrack::GateMode::Last:
        break;
    }
    return false;
}

float EnvelopeTrackEngine::cvOutput(int index) const {
    if (mute()) {
        return (_runActive ? _run.levelLow() : idleMv()) * 0.001f;
    }
    return levelMv() * 0.001f;
}

void EnvelopeTrackEngine::trigger(uint32_t timeMs) {
    if (!_runActive) {
        beginRun(timeMs);
    }
}

void EnvelopeTrackEngine::resetTransport() {
    // no End Event; the CV falls to the low level over ResetRampMs
    if (_runActive) {
        _rampFromMv = levelMv();
        _rampStartMs = _engine.passMs();
        _rampActive = true;
    }
    _runActive = false;
    _orderIndex = 0;
    _pulseActive = false;
    _autoStartPending = _envelopeTrack.autoStart();
}

float EnvelopeTrackEngine::segmentProgress() const {
    if (!_runActive || _segLengthMs == 0) {
        return 1.f;
    }
    return clamp(float(nowMs() - _segStartMs) / _segLengthMs, 0.f, 1.f);
}

uint32_t EnvelopeTrackEngine::nowMs() const {
    return os::ticks() / os::time::ms(1);
}

void EnvelopeTrackEngine::mixEntropy() {
    uint32_t h = _rngState ^ (os::ticks() * 0x9e3779b9u);
    for (int i = 0; i < CONFIG_CV_INPUT_CHANNELS; ++i) {
        float volts = _engine.cvInput().channel(i);
        uint32_t bits;
        std::memcpy(&bits, &volts, sizeof(bits));
        h = (h ^ bits) * 0x85ebca6bu;
        h ^= h >> 13;
    }
    _rngState = h ? h : 0x9e3779b9u;
}

uint32_t EnvelopeTrackEngine::roll() {
    // xorshift32
    uint32_t x = _rngState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    _rngState = x;
    return x;
}

void EnvelopeTrackEngine::updateTriggerInput(uint32_t now) {
    auto input = _envelopeTrack.triggerInput();
    bool changed = input != _lastTriggerInput;
    _lastTriggerInput = input;
    if (input == EnvelopeTrack::TriggerInput::None) {
        _triggerArmed = false;
        return;
    }

    int sourceTrack = _envelopeTrack.triggerSourceTrack();
    if (sourceTrack >= 0) {
        // another track's gate, as if patched into a CV input: trigger on its rising edge.
        // A gate that is already high when the source is chosen must fall first.
        bool gate = _engine.trackEngine(sourceTrack).unmutedGate();
        if (changed) {
            _triggerArmed = !gate;
        } else if (_triggerArmed && gate) {
            _triggerArmed = false;
            trigger(now);
        } else if (!gate) {
            _triggerArmed = true;
        }
        return;
    }

    float volts = _engine.cvInput().channel(int(input) - int(EnvelopeTrack::TriggerInput::CvIn1));
    float threshold = _envelopeTrack.triggerThreshold() * 0.001f;

    if (changed) {
        // an input that is already high when chosen must fall first, as with a track gate
        _triggerArmed = volts < threshold - 0.1f;
    } else if (_triggerArmed) {
        if (volts > threshold) {
            _triggerArmed = false;
            trigger(now);
        }
    } else if (volts < threshold - 0.1f) {
        // hysteresis: re-arm only once the input has fallen clearly below the threshold
        _triggerArmed = true;
    }
}

void EnvelopeTrackEngine::beginRun(uint32_t now) {
    if (!_rngPinned) {
        mixEntropy();
    }

    const auto &sequence = this->sequence();
    int count = sequence.envelopeCount();

    int index;
    switch (sequence.playOrder()) {
    case EnvelopeTrack::PlayOrder::Random:
        index = roll() % count;
        break;
    case EnvelopeTrack::PlayOrder::InOrder:
    default:
        index = _orderIndex % count;
        _orderIndex = (index + 1) % count;
        break;
    }

    // snapshot: the Run keeps these settings until it ends
    _run = sequence.envelope(index);
    _runEnvelopeIndex = index;
    _runActive = true;
    _rampActive = false;
    _hasPlayed = true;
    _lastLowMv = _run.levelLow();
    _runStartMs = now;
    _runDeclaredMs = 0;
    ++_runsStarted;

    fireEvent(Event::Start, now);
    beginSegment(Envelope::Rise, now);
}

void EnvelopeTrackEngine::beginSegment(int segment, uint32_t startMs) {
    const auto &settings = _run.segment(segment);

    // the length is fixed the moment the Segment begins
    float sourceVolts = settings.isSampled() ? _engine.cvInput().channel(settings.source() - 1) : 0.f;
    uint32_t length = settings.lengthMs(sourceVolts, _envelopeTrack.timeScale());
    if (segment != Envelope::Top && length < 1) {
        length = 1;
    }

    _segment = segment;
    _segStartMs = startMs;
    _segLengthMs = length;
    _runDeclaredMs += length;
}

void EnvelopeTrackEngine::fireEvent(Event event, uint32_t now) {
    if (_envelopeTrack.gateMode() == EnvelopeTrack::GateMode::Pulse && _envelopeTrack.pulseOn(event)) {
        _pulseActive = true;
        _pulseStartMs = now;
    }

    uint8_t targets = _run.targets(event);
    // effective chance = chance + event bias (read now), clamped to 0..100%
    int chance = clamp(_run.chance(event) * 100 + _envelopeTrack.eventBias() * EnvelopeTrack::ChanceMax, 0, ChanceScale);
    if (targets == 0 || chance == 0) {
        return;
    }

    // roll separately for each Target
    for (int trackIndex = 0; trackIndex < CONFIG_TRACK_COUNT; ++trackIndex) {
        if ((targets & (1 << trackIndex)) && int(roll() % ChanceScale) < chance) {
            _engine.queueEnvelopeTrigger(trackIndex);
        }
    }
}

int EnvelopeTrackEngine::idleMv() const {
    return _hasPlayed ? _lastLowMv : sequence().envelope(0).levelLow();
}

float EnvelopeTrackEngine::levelMv() const {
    if (!_runActive) {
        if (_rampActive) {
            float x = clamp(float(nowMs() - _rampStartMs) / ResetRampMs, 0.f, 1.f);
            return _rampFromMv + (idleMv() - _rampFromMv) * x;
        }
        return idleMv();
    }

    float low = _run.levelLow();
    float high = _run.levelHigh();
    float x = segmentProgress();

    switch (_segment) {
    case Envelope::Rise:
        return low + (high - low) * EnvelopeTrack::applyResponse(_run.riseResponse(), x);
    case Envelope::Top:
        return high;
    case Envelope::Fall:
        return low + (high - low) * EnvelopeTrack::applyResponse(_run.fallResponse(), 1.f - x);
    }
    return low;
}
