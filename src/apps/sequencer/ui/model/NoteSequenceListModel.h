#pragma once

#include "Config.h"

#include "RoutableListModel.h"

#include "model/NoteSequence.h"
#include "model/Project.h"
#include "model/Scale.h"

class NoteSequenceListModel : public RoutableListModel {
public:
    enum Item {
        FirstStep,
        LastStep,
        RunMode,
        Divisor,
        ResetMeasure,
        Scale,
        RootNote,
        Mode,
        TonnetzGrid,
        TonnetzStartChord,
        TonnetzHome,
        TonnetzRangeDown,
        TonnetzRangeUp,
        TonnetzAdvance,
        TonnetzMove,
        TonnetzDistance,
        TonnetzWeightR,
        TonnetzWeightL,
        TonnetzWeightP,
        TonnetzCvRead,
        TonnetzBuffer,
        TonnetzSplit,
        Last
    };

    NoteSequenceListModel()
    {}

    void setSequence(NoteSequence *sequence) {
        _sequence = sequence;
    }

    // for the project root note, which the Tonnetz Home row shows when Root Note is Default
    void setProject(const Project *project) {
        _project = project;
    }

    // Rows up to Mode are always shown; the Tonnetz rows below it only in
    // Tonnetz mode, and only those that apply to its settings. Rows before
    // Mode map one to one to items, so quick edit can use items as rows.
    virtual int rows() const override {
        if (!_sequence) {
            return 0;
        }
        int count = 0;
        for (uint32_t mask = visibleMask(); mask; mask &= mask - 1) {
            ++count;
        }
        return count;
    }

    virtual int columns() const override {
        return 2;
    }

    virtual void cell(int row, int column, StringBuilder &str) const override {
        Item item = itemForRow(row);
        if (item == Last) {
            return;
        }
        if (column == 0) {
            formatName(item, str);
        } else if (column == 1) {
            formatValue(item, str);
        }
    }

    virtual void edit(int row, int column, int value, bool shift) override {
        Item item = itemForRow(row);
        if (column == 1 && item != Last) {
            editValue(item, value, shift);
        }
    }

    virtual int indexedCount(int row) const override {
        Item item = itemForRow(row);
        return item == Last ? -1 : indexedCountValue(item);
    }

    virtual int indexed(int row) const override {
        Item item = itemForRow(row);
        return item == Last ? -1 : indexedValue(item);
    }

    virtual void setIndexed(int row, int index) override {
        Item item = itemForRow(row);
        if (item != Last && index >= 0 && index < indexedCount(row)) {
            setIndexedValue(item, index);
        }
    }

    // one bit per item that has a row
    uint32_t visibleMask() const {
        if (!_sequence) {
            return 0;
        }
        uint32_t mask = (1u << (Mode + 1)) - 1;
        if (_sequence->isTonnetz()) {
            mask |= (1u << TonnetzGrid) | (1u << TonnetzHome) | (1u << TonnetzRangeDown) | (1u << TonnetzRangeUp) |
                    (1u << TonnetzAdvance) | (1u << TonnetzMove);
            if (_sequence->tonnetzGrid() == Tonnetz::Grid::Chromatic) {
                mask |= 1u << TonnetzStartChord;
            }
            auto source = _sequence->tonnetzMoveSource();
            if (source == NoteSequence::TonnetzMoveSource::Random) {
                mask |= (1u << TonnetzDistance) | (1u << TonnetzWeightR) | (1u << TonnetzWeightL) |
                        (1u << TonnetzWeightP);
            } else if (source != NoteSequence::TonnetzMoveSource::Steps) {
                mask |= 1u << TonnetzCvRead;
                if (_sequence->tonnetzCvRead() == NoteSequence::TonnetzCvRead::Level) {
                    mask |= (1u << TonnetzBuffer) | (1u << TonnetzSplit);
                }
            }
        }
        return mask;
    }

    bool isVisible(Item item) const {
        return item >= 0 && item < Last && (visibleMask() & (1u << item));
    }

    Item itemForRow(int row) const {
        if (row < 0) {
            return Last;
        }
        uint32_t mask = visibleMask();
        for (int item = 0; item < Last; ++item) {
            if ((mask & (1u << item)) && row-- == 0) {
                return Item(item);
            }
        }
        return Last;
    }

    virtual Routing::Target routingTarget(int row) const override {
        switch (itemForRow(row)) {
        case Divisor:
            return Routing::Target::Divisor;
        case FirstStep:
            return Routing::Target::FirstStep;
        case LastStep:
            return Routing::Target::LastStep;
        case RunMode:
            return Routing::Target::RunMode;
        case Scale:
            return Routing::Target::Scale;
        case RootNote:
            return Routing::Target::RootNote;
        default:
            return Routing::Target::None;
        }
    }

private:
    static const char *itemName(Item item) {
        switch (item) {
        case FirstStep:         return "First Step";
        case LastStep:          return "Last Step";
        case RunMode:           return "Run Mode";
        case Divisor:           return "Divisor";
        case ResetMeasure:      return "Reset Measure";
        case Scale:             return "Scale";
        case RootNote:          return "Root Note";
        case Mode:              return "Mode";
        case TonnetzGrid:       return "Grid";
        case TonnetzStartChord: return "Start Chord";
        case TonnetzHome:       return "Home";
        case TonnetzRangeDown:  return "Range Down";
        case TonnetzRangeUp:    return "Range Up";
        case TonnetzAdvance:    return "Advance";
        case TonnetzMove:       return "Move";
        case TonnetzDistance:   return "Distance";
        case TonnetzWeightR:    return "R Weight";
        case TonnetzWeightL:    return "L Weight";
        case TonnetzWeightP:    return "P Weight";
        case TonnetzCvRead:     return "CV Read";
        case TonnetzBuffer:     return "Buffer";
        case TonnetzSplit:      return "Split";
        case Last:              break;
        }
        return nullptr;
    }

    void formatName(Item item, StringBuilder &str) const {
        str(itemName(item));
    }

    void formatValue(Item item, StringBuilder &str) const {
        switch (item) {
        case FirstStep:
            _sequence->printFirstStep(str);
            break;
        case LastStep:
            _sequence->printLastStep(str);
            break;
        case RunMode:
            _sequence->printRunMode(str);
            break;
        case Divisor:
            _sequence->printDivisor(str);
            break;
        case ResetMeasure:
            _sequence->printResetMeasure(str);
            break;
        case Scale:
            _sequence->printScale(str);
            break;
        case RootNote:
            _sequence->printRootNote(str);
            break;
        case Mode:
            _sequence->printMode(str);
            break;
        case TonnetzGrid:
            _sequence->printTonnetzGrid(str);
            break;
        case TonnetzStartChord:
            _sequence->printTonnetzStartChord(str);
            break;
        case TonnetzHome:
            _sequence->printTonnetzHome(str, _project ? _project->rootNote() : 0);
            break;
        case TonnetzRangeDown:
            _sequence->printTonnetzRangeDown(str);
            break;
        case TonnetzRangeUp:
            _sequence->printTonnetzRangeUp(str);
            break;
        case TonnetzAdvance:
            _sequence->printTonnetzAdvance(str);
            break;
        case TonnetzMove:
            _sequence->printTonnetzMoveSource(str);
            break;
        case TonnetzDistance:
            _sequence->printTonnetzDistance(str);
            break;
        case TonnetzWeightR:
            _sequence->printTonnetzWeightR(str);
            break;
        case TonnetzWeightL:
            _sequence->printTonnetzWeightL(str);
            break;
        case TonnetzWeightP:
            _sequence->printTonnetzWeightP(str);
            break;
        case TonnetzCvRead:
            _sequence->printTonnetzCvRead(str);
            break;
        case TonnetzBuffer:
            _sequence->printTonnetzBuffer(str);
            break;
        case TonnetzSplit:
            _sequence->printTonnetzSplit(str);
            break;
        case Last:
            break;
        }
    }

    void editValue(Item item, int value, bool shift) {
        switch (item) {
        case FirstStep:
            _sequence->editFirstStep(value, shift);
            break;
        case LastStep:
            _sequence->editLastStep(value, shift);
            break;
        case RunMode:
            _sequence->editRunMode(value, shift);
            break;
        case Divisor:
            _sequence->editDivisor(value, shift);
            break;
        case ResetMeasure:
            _sequence->editResetMeasure(value, shift);
            break;
        case Scale:
            _sequence->editScale(value, shift);
            break;
        case RootNote:
            _sequence->editRootNote(value, shift);
            break;
        case Mode:
            _sequence->editMode(value, shift);
            break;
        case TonnetzGrid:
            _sequence->editTonnetzGrid(value, shift);
            break;
        case TonnetzStartChord:
            _sequence->editTonnetzStartChord(value, shift);
            break;
        case TonnetzHome:
            _sequence->editTonnetzHomeOctave(value, shift);
            break;
        case TonnetzRangeDown:
            _sequence->editTonnetzRangeDown(value, shift);
            break;
        case TonnetzRangeUp:
            _sequence->editTonnetzRangeUp(value, shift);
            break;
        case TonnetzAdvance:
            _sequence->editTonnetzAdvance(value, shift);
            break;
        case TonnetzMove:
            _sequence->editTonnetzMoveSource(value, shift);
            break;
        case TonnetzDistance:
            _sequence->editTonnetzDistance(value, shift);
            break;
        case TonnetzWeightR:
            _sequence->editTonnetzWeightR(value, shift);
            break;
        case TonnetzWeightL:
            _sequence->editTonnetzWeightL(value, shift);
            break;
        case TonnetzWeightP:
            _sequence->editTonnetzWeightP(value, shift);
            break;
        case TonnetzCvRead:
            _sequence->editTonnetzCvRead(value, shift);
            break;
        case TonnetzBuffer:
            _sequence->editTonnetzBuffer(value, shift);
            break;
        case TonnetzSplit:
            _sequence->editTonnetzSplit(value, shift);
            break;
        case Last:
            break;
        }
    }

    int indexedCountValue(Item item) const {
        switch (item) {
        case FirstStep:
        case LastStep:
            return 16;
        case RunMode:
            return int(Types::RunMode::Last);
        case Divisor:
        case ResetMeasure:
            return 16;
        case Scale:
            return Scale::Count + 1;
        case RootNote:
            return 12 + 1;
        case Mode:
            return int(NoteSequence::Mode::Last);
        case TonnetzGrid:
            return int(Tonnetz::Grid::Last);
        case TonnetzStartChord:
            return int(Tonnetz::StartChord::Last);
        default:
            break;
        }
        return -1;
    }

    int indexedValue(Item item) const {
        switch (item) {
        case FirstStep:
            return _sequence->firstStep();
        case LastStep:
            return _sequence->lastStep();
        case RunMode:
            return int(_sequence->runMode());
        case Divisor:
            return _sequence->indexedDivisor();
        case ResetMeasure:
            return _sequence->resetMeasure();
        case Scale:
            return _sequence->indexedScale();
        case RootNote:
            return _sequence->indexedRootNote();
        case Mode:
            return int(_sequence->mode());
        case TonnetzGrid:
            return int(_sequence->tonnetzGrid());
        case TonnetzStartChord:
            return int(_sequence->tonnetzStartChord());
        default:
            break;
        }
        return -1;
    }

    void setIndexedValue(Item item, int index) {
        switch (item) {
        case FirstStep:
            return _sequence->setFirstStep(index);
        case LastStep:
            return _sequence->setLastStep(index);
        case RunMode:
            return _sequence->setRunMode(Types::RunMode(index));
        case Divisor:
            return _sequence->setIndexedDivisor(index);
        case ResetMeasure:
            return _sequence->setResetMeasure(index);
        case Scale:
            return _sequence->setIndexedScale(index);
        case RootNote:
            return _sequence->setIndexedRootNote(index);
        case Mode:
            return _sequence->setMode(NoteSequence::Mode(index));
        case TonnetzGrid:
            return _sequence->setTonnetzGrid(Tonnetz::Grid(index));
        case TonnetzStartChord:
            return _sequence->setTonnetzStartChord(Tonnetz::StartChord(index));
        default:
            break;
        }
    }

    NoteSequence *_sequence;
    const Project *_project = nullptr;
};
