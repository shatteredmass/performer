#pragma once

#include "Config.h"

#include "RoutableListModel.h"

#include "model/EnvelopeTrack.h"

// Per-track settings of an Envelope Track (SPEC.md 3.3), shown on the Track page.
class EnvelopeTrackListModel : public RoutableListModel {
public:
    void setTrack(EnvelopeTrack &track) {
        _track = &track;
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
        TriggerInput,
        TriggerThreshold,
        AutoStart,
        GateMode,
        PulseEvents,
        TimeScale,
        EventBias,
        Last
    };

    static const char *itemName(Item item) {
        switch (item) {
        case TriggerInput:      return "Trigger Input";
        case TriggerThreshold:  return "Threshold";
        case AutoStart:         return "Auto Start";
        case GateMode:          return "Gate Mode";
        case PulseEvents:       return "Pulse At";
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
        case TriggerInput:
            _track->printTriggerInput(str);
            break;
        case TriggerThreshold:
            if (_track->triggerSourceTrack() >= 0) {
                str("-"); // a track gate needs no threshold
            } else {
                _track->printTriggerThreshold(str);
            }
            break;
        case AutoStart:
            _track->printAutoStart(str);
            break;
        case GateMode:
            _track->printGateMode(str);
            break;
        case PulseEvents:
            _track->printPulseEvents(str);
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
        case PulseEvents:
            _track->editPulseEvents(value, shift);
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

    EnvelopeTrack *_track;
};
