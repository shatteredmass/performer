#pragma once

#include "Config.h"

#include "RoutableListModel.h"

#include "model/Project.h"
#include "model/EnvelopeTrack.h"

// Pattern-level settings of an Envelope Track, shown on the Envelope Sequence page: how many
// Envelopes the pattern has and the order they play in. The Envelopes themselves are edited on
// the Envelope page only.
//
// The pattern is looked up on every access: a snapshot changes selectedPatternIndex() without
// re-entering the page.
class EnvelopeSequenceListModel : public RoutableListModel {
public:
    enum Item {
        EnvelopeCount,
        PlayOrder,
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
            str(itemName(Item(row)));
        } else if (column == 1) {
            formatValue(Item(row), str);
        }
    }

    virtual void edit(int row, int column, int value, bool shift) override {
        if (column == 1) {
            editValue(Item(row), value);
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

private:
    void formatValue(Item item, StringBuilder &str) const {
        switch (item) {
        case EnvelopeCount: str("%d", sequence().envelopeCount()); break;
        case PlayOrder:     str(EnvelopeTrack::playOrderName(sequence().playOrder())); break;
        case Last:          break;
        }
    }

    void editValue(Item item, int value) {
        auto &sequence = this->sequence();
        switch (item) {
        case EnvelopeCount: sequence.setEnvelopeCount(sequence.envelopeCount() + value); break;
        case PlayOrder:     sequence.setPlayOrder(ModelUtils::adjustedEnum(sequence.playOrder(), value)); break;
        case Last:          break;
        }
    }

    static const char *itemName(Item item) {
        switch (item) {
        case EnvelopeCount: return "Envelopes";
        case PlayOrder:     return "Play Order";
        case Last:          break;
        }
        return nullptr;
    }

    EnvelopeTrack *_track = nullptr;
    Project *_project = nullptr;
};
