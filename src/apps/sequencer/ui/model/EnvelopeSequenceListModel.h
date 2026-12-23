#pragma once

#include "Config.h"

#include "RoutableListModel.h"

#include "model/Project.h"
#include "model/EnvelopeTrack.h"

// Per-pattern settings of an Envelope Track (SPEC.md 3.1, 3.2), shown on the Envelope SEQ page.
// Rows from Envelope on edit the selected Envelope (Project::selectedEnvelopeIndex).
// The STEPS page edits through editEnvelope() too, so both pages change values the same way.
//
// The pattern is looked up on every access: a snapshot changes selectedPatternIndex() without
// re-entering the page.
class EnvelopeSequenceListModel : public RoutableListModel {
public:
    typedef EnvelopeTrack::Envelope Envelope;
    typedef EnvelopeTrack::Event Event;

    enum Item {
        EnvelopeCount,
        PlayOrder,
        EnvelopeIndex,
        RiseSource,
        RiseLength,
        RiseMax,
        RiseCurve,
        TopSource,
        TopLength,
        TopMax,
        FallSource,
        FallLength,
        FallMax,
        FallCurve,
        LevelLow,
        LevelHigh,
        StartChance,
        StartTargets,
        PeakChance,
        PeakTargets,
        ReleaseChance,
        ReleaseTargets,
        EndChance,
        EndTargets,
        Last
    };

    void setTrack(EnvelopeTrack &track) { _track = &track; }
    void setProject(Project &project) { _project = &project; }

    EnvelopeTrack::Sequence &sequence() const {
        return _track->sequence(_project->selectedPatternIndex());
    }

    virtual int rows() const override {
        return (_track && _project) ? Last : 0;
    }

    virtual int columns() const override {
        return 2;
    }

    virtual void cell(int row, int column, StringBuilder &str) const override {
        if (column == 0) {
            formatName(Item(row), _project->selectedEnvelopeIndex(), str);
        } else if (column == 1) {
            formatValue(Item(row), _project->selectedEnvelopeIndex(), str);
        }
    }

    virtual void edit(int row, int column, int value, bool shift) override {
        if (column == 1) {
            editValue(Item(row), _project->selectedEnvelopeIndex(), value, shift);
        }
    }

    // quick edit: step buttons choose the Envelope Count (1-4) or the Play Order
    virtual int indexedCount(int row) const override {
        switch (Item(row)) {
        case EnvelopeCount: return EnvelopeTrack::MaxEnvelopes;
        case PlayOrder:     return int(EnvelopeTrack::PlayOrder::Last);
        default:            return 0;
        }
    }

    virtual int indexed(int row) const override {
        switch (Item(row)) {
        case EnvelopeCount: return sequence().envelopeCount() - 1;
        case PlayOrder:     return int(sequence().playOrder());
        default:            return -1;
        }
    }

    virtual void setIndexed(int row, int index) override {
        if (index < 0 || index >= indexedCount(row)) {
            return;
        }
        switch (Item(row)) {
        case EnvelopeCount: sequence().setEnvelopeCount(index + 1); break;
        case PlayOrder:     sequence().setPlayOrder(EnvelopeTrack::PlayOrder(index)); break;
        default:            break;
        }
    }

    virtual Routing::Target routingTarget(int row) const override {
        return Routing::Target::None;
    }

    //----------------------------------------
    // Shared with the STEPS page
    //----------------------------------------

    void formatName(Item item, int envelopeIndex, StringBuilder &str) const {
        int segment = segmentOf(item);
        if (segment >= 0 && isLengthItem(item) && sequence().envelope(envelopeIndex).segment(segment).isSampled()) {
            str("%s Min", segmentName(segment));
            return;
        }
        str(itemName(item));
    }

    void formatValue(Item item, int envelopeIndex, StringBuilder &str) const {
        const auto &sequence = this->sequence();
        const auto &envelope = sequence.envelope(envelopeIndex);
        int segment = segmentOf(item);
        switch (item) {
        case EnvelopeCount:
            str("%d", sequence.envelopeCount());
            break;
        case PlayOrder:
            str(EnvelopeTrack::playOrderName(sequence.playOrder()));
            break;
        case EnvelopeIndex:
            str("%d", envelopeIndex + 1);
            break;
        case RiseSource:
        case TopSource:
        case FallSource:
            printSource(str, envelope.segment(segment).source());
            break;
        case RiseLength:
        case TopLength:
        case FallLength: {
            const auto &s = envelope.segment(segment);
            EnvelopeTrack::printLength(str, EnvelopeTrack::lengthIndexToMs(s.isSampled() ? s.minIndex() : s.fixedIndex()));
            break;
        }
        case RiseMax:
        case TopMax:
        case FallMax: {
            const auto &s = envelope.segment(segment);
            if (s.isSampled()) {
                EnvelopeTrack::printLength(str, EnvelopeTrack::lengthIndexToMs(s.maxIndex()));
            } else {
                str("-");
            }
            break;
        }
        case RiseCurve:
            str(EnvelopeTrack::responseName(envelope.riseResponse()));
            break;
        case FallCurve:
            str(EnvelopeTrack::responseName(envelope.fallResponse()));
            break;
        case LevelLow:
            str("%+.2fV", envelope.levelLow() * 0.001f);
            break;
        case LevelHigh:
            str("%+.2fV", envelope.levelHigh() * 0.001f);
            break;
        case StartChance:
        case PeakChance:
        case ReleaseChance:
        case EndChance:
            printChance(str, envelope.chance(eventOf(item)));
            break;
        case StartTargets:
        case PeakTargets:
        case ReleaseTargets:
        case EndTargets:
            printTargets(str, envelope.targets(eventOf(item)));
            break;
        case Last:
            break;
        }
    }

    void editValue(Item item, int envelopeIndex, int value, bool shift) {
        auto &sequence = this->sequence();
        auto &envelope = sequence.envelope(envelopeIndex);
        int segment = segmentOf(item);
        int lengthStep = value * (shift ? 1 : 5);
        switch (item) {
        case EnvelopeCount:
            sequence.setEnvelopeCount(sequence.envelopeCount() + value);
            break;
        case PlayOrder:
            sequence.setPlayOrder(ModelUtils::adjustedEnum(sequence.playOrder(), value));
            break;
        case EnvelopeIndex:
            _project->setSelectedEnvelopeIndex(envelopeIndex + value);
            break;
        case RiseSource:
        case TopSource:
        case FallSource: {
            auto &s = envelope.segment(segment);
            s.setSource(s.source() + value);
            break;
        }
        case RiseLength:
        case TopLength:
        case FallLength: {
            auto &s = envelope.segment(segment);
            if (s.isSampled()) {
                s.setMinIndex(s.minIndex() + lengthStep);
            } else {
                s.editFixedLength(value, shift, segment == Envelope::Top);
            }
            break;
        }
        case RiseMax:
        case TopMax:
        case FallMax: {
            auto &s = envelope.segment(segment);
            if (s.isSampled()) {
                s.setMaxIndex(s.maxIndex() + lengthStep);
            }
            break;
        }
        case RiseCurve:
            envelope.setRiseResponse(ModelUtils::adjustedEnum(envelope.riseResponse(), value));
            break;
        case FallCurve:
            envelope.setFallResponse(ModelUtils::adjustedEnum(envelope.fallResponse(), value));
            break;
        case LevelLow:
            envelope.setLevelLow(envelope.levelLow() + value * (shift ? 10 : 100));
            break;
        case LevelHigh:
            envelope.setLevelHigh(envelope.levelHigh() + value * (shift ? 10 : 100));
            break;
        case StartChance:
        case PeakChance:
        case ReleaseChance:
        case EndChance:
            envelope.setChance(eventOf(item), envelope.chance(eventOf(item)) + value);
            break;
        case StartTargets:
        case PeakTargets:
        case ReleaseTargets:
        case EndTargets:
            // edited on the STEPS page (steps 9-16)
            break;
        case Last:
            break;
        }
    }

    // Moves Low and High together by mv, keeping the range inside -5..+5 V.
    static void shiftLevels(Envelope &envelope, int mv) {
        int low = envelope.levelLow();
        int high = envelope.levelHigh();
        int delta = clamp(mv, -5000 - low, 5000 - high);
        if (delta > 0) {
            envelope.setLevelHigh(high + delta);
            envelope.setLevelLow(low + delta);
        } else {
            envelope.setLevelLow(low + delta);
            envelope.setLevelHigh(high + delta);
        }
    }

    // The length row of a Segment (Rise, Top, Fall).
    static Item lengthItem(int segment) {
        static const Item items[] = { RiseLength, TopLength, FallLength };
        return items[segment];
    }

    static Item maxItem(int segment) {
        static const Item items[] = { RiseMax, TopMax, FallMax };
        return items[segment];
    }

    static Item chanceItem(Event event) {
        static const Item items[] = { StartChance, PeakChance, ReleaseChance, EndChance };
        return items[int(event)];
    }

    static const char *segmentName(int segment) {
        static const char *names[] = { "Rise", "Top", "Fall" };
        return names[segment];
    }

    static void printSource(StringBuilder &str, int source) {
        if (source == 0) {
            str("Fixed");
        } else {
            str("CV In %d", source);
        }
    }

    static void printChance(StringBuilder &str, int chance) {
        str("%.1f%%", chance * 100.f / EnvelopeTrack::ChanceMax);
    }

    // "1-3----8": the track number where it is a Target, '-' where not
    static void printTargets(StringBuilder &str, uint8_t targets) {
        for (int i = 0; i < CONFIG_TRACK_COUNT; ++i) {
            str("%c", (targets & (1 << i)) ? char('1' + i) : '-');
        }
    }

private:
    static int segmentOf(Item item) {
        switch (item) {
        case RiseSource: case RiseLength: case RiseMax: case RiseCurve:
            return Envelope::Rise;
        case TopSource: case TopLength: case TopMax:
            return Envelope::Top;
        case FallSource: case FallLength: case FallMax: case FallCurve:
            return Envelope::Fall;
        default:
            return -1;
        }
    }

    static bool isLengthItem(Item item) {
        return item == RiseLength || item == TopLength || item == FallLength;
    }

    static Event eventOf(Item item) {
        switch (item) {
        case StartChance: case StartTargets:        return Event::Start;
        case PeakChance: case PeakTargets:          return Event::Peak;
        case ReleaseChance: case ReleaseTargets:    return Event::Release;
        default:                                    return Event::End;
        }
    }

    static const char *itemName(Item item) {
        switch (item) {
        case EnvelopeCount:     return "Envelopes";
        case PlayOrder:         return "Play Order";
        case EnvelopeIndex:     return "Envelope";
        case RiseSource:        return "Rise Source";
        case RiseLength:        return "Rise";
        case RiseMax:           return "Rise Max";
        case RiseCurve:         return "Rise Curve";
        case TopSource:         return "Top Source";
        case TopLength:         return "Top";
        case TopMax:            return "Top Max";
        case FallSource:        return "Fall Source";
        case FallLength:        return "Fall";
        case FallMax:           return "Fall Max";
        case FallCurve:         return "Fall Curve";
        case LevelLow:          return "Low";
        case LevelHigh:         return "High";
        case StartChance:       return "Start Chance";
        case StartTargets:      return "Start Targets";
        case PeakChance:        return "Peak Chance";
        case PeakTargets:       return "Peak Targets";
        case ReleaseChance:     return "Rel Chance";
        case ReleaseTargets:    return "Rel Targets";
        case EndChance:         return "End Chance";
        case EndTargets:        return "End Targets";
        case Last:              break;
        }
        return nullptr;
    }

    EnvelopeTrack *_track = nullptr;
    Project *_project = nullptr;
};
