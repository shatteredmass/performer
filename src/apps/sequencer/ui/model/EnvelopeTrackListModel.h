#pragma once

#include "Config.h"

#include "RoutableListModel.h"

#include "model/EnvelopeTrack.h"

// Per-track settings of an Envelope Track, shown on the Track page: what starts a Run and what
// the track outputs. Threshold shows only while a CV input is the Trigger Input. Pulse At is set on
// the Envelope page, next to the Events it marks.
class EnvelopeTrackListModel : public RoutableListModel {
public:
    void setTrack(EnvelopeTrack &track) {
        _track = &track;
    }

    virtual int rows() const override {
        return showThreshold() ? Last : Last - 1;
    }

    virtual int columns() const override {
        return 2;
    }

    virtual void cell(int row, int column, StringBuilder &str) const override {
        if (column == 0) {
            str(itemName(itemForRow(row)));
        } else if (column == 1) {
            formatValue(itemForRow(row), str);
        }
    }

    virtual void edit(int row, int column, int value, bool shift) override {
        if (column == 1) {
            editValue(itemForRow(row), value, shift);
        }
    }

    virtual Routing::Target routingTarget(int row) const override {
        switch (itemForRow(row)) {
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
        case TimeScale:         return "Time Scale";
        case EventBias:         return "Event Bias";
        case Last:              break;
        }
        return nullptr;
    }

    bool showThreshold() const {
        return _track->triggerInput() >= EnvelopeTrack::TriggerInput::CvIn1 && _track->triggerSourceTrack() < 0;
    }

    // rows skip Threshold while it is hidden
    Item itemForRow(int row) const {
        if (!showThreshold() && row >= TriggerThreshold) {
            ++row;
        }
        return Item(row);
    }

    void formatValue(Item item, StringBuilder &str) const {
        switch (item) {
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
