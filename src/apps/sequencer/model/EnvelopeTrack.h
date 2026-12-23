#pragma once

#include <cstdlib>

#include "Config.h"
#include "Serialize.h"
#include "ModelUtils.h"
#include "Routing.h"

#include "core/math/Math.h"
#include "core/utils/StringBuilder.h"

#include <array>
#include <cstdint>

// Envelope Track: envelopes timed in seconds that start each other by chance.
// See SPEC.md and CONTEXT.md for behavior and terminology.
class EnvelopeTrack {
public:
    //----------------------------------------
    // Types
    //----------------------------------------

    static constexpr int MaxEnvelopes = 4;
    static constexpr int EventCount = 4;

    // log length index: 0 = 1 ms, 468 = 1 s, 1023 = 1 h
    static constexpr int LengthIndexMax = 1023;
    static constexpr int LengthIndexOneSecond = 468;
    static constexpr int ZeroLengthIndex = -1; // fixed Top only
    static constexpr uint32_t MaxLengthMs = 3600000;

    static constexpr int ChanceMax = 16; // 16 steps of 6.25%

    enum class Event : uint8_t {
        Start,
        Peak,
        Release,
        End,
        Last
    };

    static const char *eventName(Event event) {
        switch (event) {
        case Event::Start:      return "Start";
        case Event::Peak:       return "Peak";
        case Event::Release:    return "Release";
        case Event::End:        return "End";
        case Event::Last:       break;
        }
        return nullptr;
    }

    enum class Response : uint8_t {
        Lin,
        Exp,
        Log,
        Last
    };

    static const char *responseName(Response response) {
        switch (response) {
        case Response::Lin:     return "Lin";
        case Response::Exp:     return "Exp";
        case Response::Log:     return "Log";
        case Response::Last:    break;
        }
        return nullptr;
    }

    // Applies a Response to a position in 0..1. All three curves are monotonic.
    static float applyResponse(Response response, float x) {
        switch (response) {
        case Response::Lin:     return x;
        case Response::Exp:     return x * x * x;
        case Response::Log:     { float y = 1.f - x; return 1.f - y * y * y; }
        case Response::Last:    break;
        }
        return x;
    }

    enum class PlayOrder : uint8_t {
        InOrder,
        Random,
        Last
    };

    static const char *playOrderName(PlayOrder playOrder) {
        switch (playOrder) {
        case PlayOrder::InOrder:    return "In Order";
        case PlayOrder::Random:     return "Random";
        case PlayOrder::Last:       break;
        }
        return nullptr;
    }

    enum class TriggerInput : uint8_t {
        None,
        CvIn1,
        CvIn2,
        CvIn3,
        CvIn4,
        Track1, // the gate of another track: Track1..Track8 (CONFIG_TRACK_COUNT)
        Track2,
        Track3,
        Track4,
        Track5,
        Track6,
        Track7,
        Track8,
        Last
    };

    enum class GateMode : uint8_t {
        Busy,
        Top,
        Pulse,
        Last
    };

    static const char *gateModeName(GateMode gateMode) {
        switch (gateMode) {
        case GateMode::Busy:    return "Busy";
        case GateMode::Top:     return "Top";
        case GateMode::Pulse:   return "Pulse";
        case GateMode::Last:    break;
        }
        return nullptr;
    }

    // Converts a log length index to milliseconds (index ZeroLengthIndex gives 0).
    // Two geometric pieces so that 1 ms, 1 s and 1 h are all exact; both have steps of about 1.49%.
    static float lengthIndexToMs(int index);

    // Formats a length in ms for display: "Off", "250 ms", "1.49 s", "90.0 s", "1.5 min".
    static void printLength(StringBuilder &str, float ms);

    //----------------------------------------
    // Segment
    //----------------------------------------

    class Segment {
    public:
        // source: 0 = Fixed, 1..4 = Sampled from CV IN 1..4

        int source() const { return _source; }
        void setSource(int source) { _source = clamp(source, 0, CONFIG_CV_INPUT_CHANNELS); }
        bool isSampled() const { return _source != 0; }

        // fixedIndex (Fixed length); ZeroLengthIndex allowed only when the segment allows zero

        int fixedIndex() const { return _fixedIndex; }
        void setFixedIndex(int index, bool allowZero = false) {
            _fixedIndex = clamp(index, allowZero ? ZeroLengthIndex : 0, LengthIndexMax);
        }

        // minIndex / maxIndex (Sampled range); never zero

        int minIndex() const { return _minIndex; }
        void setMinIndex(int index) { _minIndex = clamp(index, 0, LengthIndexMax); }

        int maxIndex() const { return _maxIndex; }
        void setMaxIndex(int index) { _maxIndex = clamp(index, 0, LengthIndexMax); }

        // Length in ms for a Segment beginning now.
        // sourceVolts is the current voltage of the source (ignored when Fixed).
        // The result is clamped to 1 ms..1 h, except a Fixed length of zero stays zero.
        uint32_t lengthMs(float sourceVolts, float timeScale) const;

        // Length used for drawing: the Fixed length or the Sampled minimum, unscaled.
        uint32_t nominalMs() const;

        // Encoder editing of the Fixed length on the log index scale:
        // one step is about 1.49%, Shift makes single-step fine adjustments.
        // allowZero only where a zero length is meaningful (Top).
        void editFixedLength(int value, bool shift, bool allowZero = false) {
            setFixedIndex(_fixedIndex + value * (shift ? 1 : 5), allowZero);
        }

        // Prints the Fixed length in seconds; "Sampled" when the length comes from a CV input.
        void printFixedLength(StringBuilder &str) const {
            if (isSampled()) {
                str("Sampled");
            } else {
                printLength(str, lengthIndexToMs(_fixedIndex));
            }
        }

        void clear(int fixedIndex);

        void write(VersionedSerializedWriter &writer) const;
        void read(VersionedSerializedReader &reader);

        bool operator==(const Segment &other) const {
            return _source == other._source && _fixedIndex == other._fixedIndex &&
                _minIndex == other._minIndex && _maxIndex == other._maxIndex;
        }

    private:
        uint8_t _source;
        int16_t _fixedIndex;
        int16_t _minIndex;
        int16_t _maxIndex;
    };

    //----------------------------------------
    // Envelope
    //----------------------------------------

    class Envelope {
    public:
        enum SegmentIndex { Rise, Top, Fall, SegmentCount };

        const Segment &segment(int index) const { return _segments[index]; }
              Segment &segment(int index)       { return _segments[index]; }

        const Segment &rise() const { return _segments[Rise]; }
              Segment &rise()       { return _segments[Rise]; }
        const Segment &top() const { return _segments[Top]; }
              Segment &top()       { return _segments[Top]; }
        const Segment &fall() const { return _segments[Fall]; }
              Segment &fall()       { return _segments[Fall]; }

        // riseResponse / fallResponse

        Response riseResponse() const { return _riseResponse; }
        void setRiseResponse(Response response) { _riseResponse = ModelUtils::clampedEnum(response); }

        Response fallResponse() const { return _fallResponse; }
        void setFallResponse(Response response) { _fallResponse = ModelUtils::clampedEnum(response); }

        // levelLow / levelHigh in mV; high is never below low

        int levelLow() const { return _levelLow; }
        void setLevelLow(int mv) {
            _levelLow = clamp(mv, -5000, 5000);
            if (_levelHigh < _levelLow) {
                _levelHigh = _levelLow;
            }
        }

        int levelHigh() const { return _levelHigh; }
        void setLevelHigh(int mv) {
            _levelHigh = clamp(mv, int(_levelLow), 5000);
        }

        // chance per Event, 0..ChanceMax

        int chance(Event event) const { return _chance[int(event)]; }
        void setChance(Event event, int chance) { _chance[int(event)] = clamp(chance, 0, ChanceMax); }

        // targets per Event, bitmask of tracks

        uint8_t targets(Event event) const { return _targets[int(event)]; }
        void setTargets(Event event, uint8_t targets) { _targets[int(event)] = targets; }
        void toggleTarget(Event event, int trackIndex) { _targets[int(event)] ^= (1 << trackIndex); }

        void clear();

        void write(VersionedSerializedWriter &writer) const;
        void read(VersionedSerializedReader &reader);

    private:
        std::array<Segment, SegmentCount> _segments;
        Response _riseResponse;
        Response _fallResponse;
        int16_t _levelLow;
        int16_t _levelHigh;
        std::array<uint8_t, EventCount> _chance;
        std::array<uint8_t, EventCount> _targets;
    };

    //----------------------------------------
    // Sequence (per pattern)
    //----------------------------------------

    class Sequence {
    public:
        // envelopeCount: 1..MaxEnvelopes

        int envelopeCount() const { return _envelopeCount; }
        void setEnvelopeCount(int count) { _envelopeCount = clamp(count, 1, MaxEnvelopes); }

        // playOrder

        PlayOrder playOrder() const { return _playOrder; }
        void setPlayOrder(PlayOrder playOrder) { _playOrder = ModelUtils::clampedEnum(playOrder); }

        // envelopes

        const Envelope &envelope(int index) const { return _envelopes[index]; }
              Envelope &envelope(int index)       { return _envelopes[index]; }

        void clear();

        void write(VersionedSerializedWriter &writer) const;
        void read(VersionedSerializedReader &reader);

    private:
        uint8_t _envelopeCount;
        PlayOrder _playOrder;
        std::array<Envelope, MaxEnvelopes> _envelopes;
    };

    typedef std::array<Sequence, CONFIG_PATTERN_COUNT + CONFIG_SNAPSHOT_COUNT> SequenceArray;

    //----------------------------------------
    // Properties (per track)
    //----------------------------------------

    // triggerInput

    TriggerInput triggerInput() const { return _triggerInput; }
    void setTriggerInput(TriggerInput triggerInput) {
        triggerInput = ModelUtils::clampedEnum(triggerInput);
        // a track can't listen to its own gate
        _triggerInput = triggerInput == ownTrackInput() ? TriggerInput::None : triggerInput;
    }

    void editTriggerInput(int value, bool shift) {
        // step over this track's own gate
        int input = int(triggerInput());
        int dir = value > 0 ? 1 : -1;
        for (int steps = std::abs(value); steps > 0; --steps) {
            int next = input + dir;
            if (next == int(ownTrackInput())) {
                next += dir;
            }
            if (next < 0 || next >= int(TriggerInput::Last)) {
                break;
            }
            input = next;
        }
        setTriggerInput(TriggerInput(input));
    }

    void printTriggerInput(StringBuilder &str) const {
        if (triggerInput() == TriggerInput::None) {
            str("None");
        } else if (triggerSourceTrack() >= 0) {
            str("T%d", triggerSourceTrack() + 1);
        } else {
            str("CV In %d", int(triggerInput()) - int(TriggerInput::CvIn1) + 1);
        }
    }

    // the track whose gate triggers this one, or -1 for None and the CV inputs
    int triggerSourceTrack() const {
        return triggerInput() >= TriggerInput::Track1 ? int(triggerInput()) - int(TriggerInput::Track1) : -1;
    }

    // triggerThreshold in mV

    int triggerThreshold() const { return _triggerThreshold; }
    // floor is -4.8 V, not -5 V: the input must fall 0.1 V below the threshold to re-arm, and
    // CV IN reads no lower than -5 V, so this leaves the re-arm level 0.1 V clear of the rail
    void setTriggerThreshold(int mv) { _triggerThreshold = clamp(mv, TriggerThresholdMinMv, 5000); }
    static constexpr int TriggerThresholdMinMv = -4800;

    void editTriggerThreshold(int value, bool shift) {
        setTriggerThreshold(triggerThreshold() + value * (shift ? 10 : 100));
    }

    void printTriggerThreshold(StringBuilder &str) const {
        str("%+.2fV", triggerThreshold() * 0.001f);
    }

    // autoStart

    bool autoStart() const { return _autoStart; }
    void setAutoStart(bool autoStart) { _autoStart = autoStart; }

    void editAutoStart(int value, bool shift) {
        setAutoStart(value > 0);
    }

    void printAutoStart(StringBuilder &str) const {
        str(autoStart() ? "On" : "Off");
    }

    // gateMode

    GateMode gateMode() const { return _gateMode; }
    void setGateMode(GateMode gateMode) { _gateMode = ModelUtils::clampedEnum(gateMode); }

    void editGateMode(int value, bool shift) {
        setGateMode(ModelUtils::adjustedEnum(gateMode(), value));
    }

    void printGateMode(StringBuilder &str) const {
        str(gateModeName(gateMode()));
    }

    // pulseEvents: the Events that give a pulse in Gate Mode Pulse, a bitmask (bit = Event)

    static constexpr uint8_t AllPulseEvents = (1 << EventCount) - 1;

    uint8_t pulseEvents() const { return _pulseEvents; }
    void setPulseEvents(uint8_t events) { _pulseEvents = events & AllPulseEvents; }
    bool pulseOn(Event event) const { return _pulseEvents & (1 << int(event)); }
    void togglePulse(Event event) { setPulseEvents(_pulseEvents ^ (1 << int(event))); }

    // the encoder steps through all 16 sets
    void editPulseEvents(int value, bool shift) {
        setPulseEvents(clamp(int(_pulseEvents) + value, 0, int(AllPulseEvents)));
    }

    // "None", "All", one name ("Peak"), two names ("Peak+End"), or initials ("SP-E")
    void printPulseEvents(StringBuilder &str) const;

    // timeScale: index 0..100 on a log scale, 0 = x0.1, 50 = x1, 100 = x10

    int timeScaleIndex() const { return _timeScale.get(isRouted(Routing::Target::TimeScale)); }
    void setTimeScaleIndex(int index, bool routed = false) {
        _timeScale.set(clamp(index, 0, 100), routed);
    }
    float timeScale() const { return timeScaleFromIndex(timeScaleIndex()); }
    static float timeScaleFromIndex(int index);

    void editTimeScale(int value, bool shift) {
        if (!isRouted(Routing::Target::TimeScale)) {
            setTimeScaleIndex(timeScaleIndex() + value * (shift ? 1 : 5));
        }
    }

    void printTimeScale(StringBuilder &str) const {
        printRouted(str, Routing::Target::TimeScale);
        str("x%.2f", timeScale());
    }

    // eventBias: -100..100 (%)

    int eventBias() const { return _eventBias.get(isRouted(Routing::Target::EventBias)); }
    void setEventBias(int eventBias, bool routed = false) {
        _eventBias.set(clamp(eventBias, -100, 100), routed);
    }

    void editEventBias(int value, bool shift) {
        if (!isRouted(Routing::Target::EventBias)) {
            setEventBias(eventBias() + value * (shift ? 1 : 5));
        }
    }

    void printEventBias(StringBuilder &str) const {
        printRouted(str, Routing::Target::EventBias);
        str("%+d%%", eventBias());
    }

    // sequences

    const SequenceArray &sequences() const { return _sequences; }
          SequenceArray &sequences()       { return _sequences; }

    const Sequence &sequence(int index) const { return _sequences[index]; }
          Sequence &sequence(int index)       { return _sequences[index]; }

    //----------------------------------------
    // Routing
    //----------------------------------------

    inline bool isRouted(Routing::Target target) const { return Routing::isRouted(target, _trackIndex); }
    inline void printRouted(StringBuilder &str, Routing::Target target) const { Routing::printRouted(str, target, _trackIndex); }
    void writeRouted(Routing::Target target, int intValue, float floatValue);

    //----------------------------------------
    // Methods
    //----------------------------------------

    EnvelopeTrack() { clear(); }

    void clear();

    void write(VersionedSerializedWriter &writer) const;
    void read(VersionedSerializedReader &reader);

private:
    void setTrackIndex(int trackIndex) {
        _trackIndex = trackIndex;
        // a track copied or pasted onto the track it listened to must not listen to itself
        setTriggerInput(_triggerInput);
    }

    TriggerInput ownTrackInput() const {
        return _trackIndex >= 0 ? TriggerInput(int(TriggerInput::Track1) + _trackIndex) : TriggerInput::Last;
    }

    int8_t _trackIndex = -1;
    TriggerInput _triggerInput;
    int16_t _triggerThreshold;
    bool _autoStart;
    GateMode _gateMode;
    uint8_t _pulseEvents;
    Routable<uint8_t> _timeScale;
    Routable<int8_t> _eventBias;

    SequenceArray _sequences;

    friend class Track;
};
