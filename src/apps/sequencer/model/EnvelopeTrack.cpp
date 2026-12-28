#include "EnvelopeTrack.h"
#include "ProjectVersion.h"

#include <cmath>

//----------------------------------------
// Lengths
//----------------------------------------

float EnvelopeTrack::lengthIndexToMs(int index) {
    if (index < 0) {
        return 0.f;
    }
    if (index <= LengthIndexOneSecond) {
        // 1 ms .. 1 s
        return std::pow(1000.f, float(index) / LengthIndexOneSecond);
    }
    // 1 s .. 1 h
    return 1000.f * std::pow(3600.f, float(index - LengthIndexOneSecond) / (LengthIndexMax - LengthIndexOneSecond));
}

void EnvelopeTrack::printLength(StringBuilder &str, float ms) {
    if (ms <= 0.f) {
        str("Off");
    } else if (ms < 1000.f) {
        str("%d ms", int(std::lround(ms)));
    } else if (ms < 10000.f) {
        str("%.2f s", ms * 0.001f);
    } else if (ms < 60000.f) {
        str("%.1f s", ms * 0.001f);
    } else {
        str("%.1f min", ms / 60000.f);
    }
}

float EnvelopeTrack::timeScaleFromIndex(int index) {
    return std::pow(10.f, (index - 50) / 50.f);
}

static uint32_t clampLengthMs(float ms) {
    return uint32_t(std::round(clamp(ms, 1.f, float(EnvelopeTrack::MaxLengthMs))));
}

//----------------------------------------
// Segment
//----------------------------------------

uint32_t EnvelopeTrack::Segment::lengthMs(float sourceVolts, float timeScale) const {
    if (!isSampled()) {
        if (_fixedIndex == ZeroLengthIndex) {
            return 0;
        }
        return clampLengthMs(lengthIndexToMs(_fixedIndex) * timeScale);
    }

    // -5 V -> min, +5 V -> max, exponential (equal voltage steps give equal length ratios)
    float minMs = lengthIndexToMs(_minIndex);
    float maxMs = lengthIndexToMs(_maxIndex);
    float t = (clamp(sourceVolts, -5.f, 5.f) + 5.f) * 0.1f;
    float ms = minMs * std::pow(maxMs / minMs, t);
    return clampLengthMs(ms * timeScale);
}

uint32_t EnvelopeTrack::Segment::nominalMs() const {
    return uint32_t(std::round(lengthIndexToMs(isSampled() ? _minIndex : _fixedIndex)));
}

void EnvelopeTrack::Segment::clear(int fixedIndex) {
    _source = 0;
    _fixedIndex = fixedIndex;
    _minIndex = 0;
    _maxIndex = LengthIndexOneSecond;
}

void EnvelopeTrack::Segment::write(VersionedSerializedWriter &writer) const {
    writer.write(_source);
    writer.write(_fixedIndex);
    writer.write(_minIndex);
    writer.write(_maxIndex);
}

void EnvelopeTrack::Segment::read(VersionedSerializedReader &reader) {
    reader.read(_source);
    reader.read(_fixedIndex);
    reader.read(_minIndex);
    reader.read(_maxIndex);

    // sanitize
    setSource(_source);
    setFixedIndex(_fixedIndex, true);
    setMinIndex(_minIndex);
    setMaxIndex(_maxIndex);
}

//----------------------------------------
// Envelope
//----------------------------------------

void EnvelopeTrack::Envelope::clear() {
    _segments[Rise].clear(LengthIndexOneSecond);
    _segments[Top].clear(ZeroLengthIndex);
    _segments[Fall].clear(LengthIndexOneSecond);
    _riseResponse = Response::Lin;
    _fallResponse = Response::Lin;
    _levelLow = 0;
    _levelHigh = 5000;
    _chance.fill(0);
    _targets.fill(0);
}

void EnvelopeTrack::Envelope::write(VersionedSerializedWriter &writer) const {
    writeArray(writer, _segments);
    writer.write(_riseResponse);
    writer.write(_fallResponse);
    writer.write(_levelLow);
    writer.write(_levelHigh);
    writeArray(writer, _chance);
    writeArray(writer, _targets);
}

void EnvelopeTrack::Envelope::read(VersionedSerializedReader &reader) {
    readArray(reader, _segments);
    reader.read(_riseResponse);
    reader.read(_fallResponse);
    reader.read(_levelLow);
    reader.read(_levelHigh);
    readArray(reader, _chance);
    readArray(reader, _targets);

    // sanitize
    _segments[Rise].setFixedIndex(_segments[Rise].fixedIndex());
    _segments[Fall].setFixedIndex(_segments[Fall].fixedIndex());
    setRiseResponse(_riseResponse);
    setFallResponse(_fallResponse);
    int high = _levelHigh;
    setLevelLow(_levelLow);
    setLevelHigh(high);
    for (int i = 0; i < EventCount; ++i) {
        setChance(Event(i), _chance[i]);
    }
}

//----------------------------------------
// Sequence
//----------------------------------------

void EnvelopeTrack::Sequence::clear() {
    _envelopeCount = 1;
    _playOrder = PlayOrder::InOrder;
    for (auto &envelope : _envelopes) {
        envelope.clear();
    }
}

void EnvelopeTrack::Sequence::write(VersionedSerializedWriter &writer) const {
    writer.write(_envelopeCount);
    writer.write(_playOrder);
    writeArray(writer, _envelopes);
}

void EnvelopeTrack::Sequence::read(VersionedSerializedReader &reader) {
    reader.read(_envelopeCount);
    reader.read(_playOrder);
    readArray(reader, _envelopes);

    // sanitize
    setEnvelopeCount(_envelopeCount);
    setPlayOrder(_playOrder);
}

//----------------------------------------
// EnvelopeTrack
//----------------------------------------

void EnvelopeTrack::printPulseEvents(StringBuilder &str) const {
    static const char *shortNames[EventCount] = { "Start", "Peak", "Rel", "End" };
    static const char initials[EventCount] = { 'S', 'P', 'R', 'E' };
    int count = 0;
    for (int i = 0; i < EventCount; ++i) {
        count += (_pulseEvents >> i) & 1;
    }
    if (count == 0) {
        str("None");
    } else if (count == EventCount) {
        str("All");
    } else if (count <= 2) {
        bool first = true;
        for (int i = 0; i < EventCount; ++i) {
            if (_pulseEvents & (1 << i)) {
                str(first ? "%s" : "+%s", count == 1 ? eventName(Event(i)) : shortNames[i]);
                first = false;
            }
        }
    } else {
        for (int i = 0; i < EventCount; ++i) {
            str("%c", (_pulseEvents & (1 << i)) ? initials[i] : '-');
        }
    }
}

void EnvelopeTrack::writeRouted(Routing::Target target, int intValue, float floatValue) {
    switch (target) {
    case Routing::Target::TimeScale:
        setTimeScaleIndex(intValue, true);
        break;
    case Routing::Target::EventBias:
        setEventBias(intValue, true);
        break;
    default:
        break;
    }
}

void EnvelopeTrack::clear() {
    setTriggerInput(TriggerInput::None);
    setTriggerThreshold(1000);
    setAutoStart(false);
    setGateMode(GateMode::Busy);
    setPulseEvents(1 << int(Event::End));
    setTimeScaleIndex(50);
    setEventBias(0);

    for (auto &sequence : _sequences) {
        sequence.clear();
    }
}

void EnvelopeTrack::write(VersionedSerializedWriter &writer) const {
    writer.write(_triggerInput);
    writer.write(_triggerThreshold);
    writer.write(_autoStart);
    writer.write(_gateMode);
    writer.write(_pulseEvents);
    writer.write(_timeScale.base);
    writer.write(_eventBias.base);
    writeArray(writer, _sequences);
}

void EnvelopeTrack::read(VersionedSerializedReader &reader) {
    reader.read(_triggerInput);
    reader.read(_triggerThreshold);
    reader.read(_autoStart);
    reader.read(_gateMode);
    reader.read(_pulseEvents);
    if (reader.dataVersion() < ProjectVersion::Version35) {
        // one Pulse Event (an Event index) before Version35
        _pulseEvents = _pulseEvents < EventCount ? (1 << _pulseEvents) : (1 << int(Event::End));
    }
    reader.read(_timeScale.base);
    reader.read(_eventBias.base);
    readArray(reader, _sequences);

    // sanitize
    setTriggerInput(_triggerInput);
    setTriggerThreshold(_triggerThreshold);
    setGateMode(_gateMode);
    setPulseEvents(_pulseEvents);
    setTimeScaleIndex(_timeScale.base);
    setEventBias(_eventBias.base);
}
