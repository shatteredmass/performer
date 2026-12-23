#pragma once

#include "Config.h"

#include "RoutableListModel.h"

#include "model/EnvelopeTrack.h"
#include "model/Project.h"

// Per-track settings of an Envelope Track (SPEC.md 3.3).
class EnvelopeTrackListModel : public RoutableListModel {
public:
    void setTrack(EnvelopeTrack &track) {
        _track = &track;
    }

    // The Rise/Top/Fall rows edit the selected pattern's envelopes. The pattern is looked up on
    // every access, because a snapshot changes selectedPatternIndex() without re-entering the page.
    void setProject(Project &project) {
        _project = &project;
    }

    virtual int rows() const override {
        return Last;
    }

    virtual int columns() const override {
        return 2;
    }

    virtual void cell(int row, int column, StringBuilder &str) const override {
        if (column == 0) {
            formatName(Item(row), str);
        } else if (column == 1) {
            formatValue(Item(row), str);
        }
    }

    virtual void edit(int row, int column, int value, bool shift) override {
        if (column == 1) {
            editValue(Item(row), value, shift);
        }
    }

    virtual Routing::Target routingTarget(int row) const override {
        switch (Item(row)) {
        case TimeScale:
            return Routing::Target::TimeScale;
        case EventBias:
            return Routing::Target::EventBias;
        default:
            return Routing::Target::None;
        }
    }

private:
    enum Item {
        Envelope,
        Rise,
        Top,
        Fall,
        TriggerInput,
        TriggerThreshold,
        AutoStart,
        GateMode,
        PulseEvent,
        TimeScale,
        EventBias,
        Last
    };

    static const char *itemName(Item item) {
        switch (item) {
        case Envelope:         return "Envelope";
        case Rise:             return "Rise";
        case Top:              return "Top";
        case Fall:             return "Fall";
        case TriggerInput:      return "Trigger Input";
        case TriggerThreshold:  return "Threshold";
        case AutoStart:         return "Auto Start";
        case GateMode:          return "Gate Mode";
        case PulseEvent:        return "Pulse Event";
        case TimeScale:         return "Time Scale";
        case EventBias:         return "Event Bias";
        case Last:              break;
        }
        return nullptr;
    }

    void formatName(Item item, StringBuilder &str) const {
        str(itemName(item));
    }

    void formatValue(Item item, StringBuilder &str) const {
        switch (item) {
        case Envelope:
            str("%d", envelopeIndex() + 1);
            break;
        case Rise:
        case Top:
        case Fall:
            sequence().envelope(envelopeIndex()).segment(int(item) - int(Item::Rise)).printFixedLength(str);
            break;
        case TriggerInput:
            _track->printTriggerInput(str);
            break;
        case TriggerThreshold:
            _track->printTriggerThreshold(str);
            break;
        case AutoStart:
            _track->printAutoStart(str);
            break;
        case GateMode:
            _track->printGateMode(str);
            break;
        case PulseEvent:
            _track->printPulseEvent(str);
            break;
        case TimeScale:
            _track->printTimeScale(str);
            break;
        case EventBias:
            _track->printEventBias(str);
            break;
        case Last:
            break;
        }
    }

    void editValue(Item item, int value, bool shift) {
        switch (item) {
        case Envelope:
            _envelopeIndex = clamp(envelopeIndex() + value, 0, sequence().envelopeCount() - 1);
            break;
        case Rise:
        case Top:
        case Fall: {
            int segmentIndex = int(item) - int(Item::Rise);
            sequence().envelope(envelopeIndex()).segment(segmentIndex)
                .editFixedLength(value, shift, item == Item::Top);
            break;
        }
        case TriggerInput:
            _track->editTriggerInput(value, shift);
            break;
        case TriggerThreshold:
            _track->editTriggerThreshold(value, shift);
            break;
        case AutoStart:
            _track->editAutoStart(value, shift);
            break;
        case GateMode:
            _track->editGateMode(value, shift);
            break;
        case PulseEvent:
            _track->editPulseEvent(value, shift);
            break;
        case TimeScale:
            _track->editTimeScale(value, shift);
            break;
        case EventBias:
            _track->editEventBias(value, shift);
            break;
        case Last:
            break;
        }
    }

    EnvelopeTrack::Sequence &sequence() const {
        return _track->sequence(_project->selectedPatternIndex());
    }

    // patterns can have different Envelope Counts, so clamp on use
    int envelopeIndex() const {
        return clamp(_envelopeIndex, 0, sequence().envelopeCount() - 1);
    }

    EnvelopeTrack *_track;
    Project *_project = nullptr;
    int _envelopeIndex = 0;
};
