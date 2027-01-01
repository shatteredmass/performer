#pragma once

#include "Config.h"
#include "Bitfield.h"
#include "Serialize.h"
#include "ModelUtils.h"
#include "Types.h"
#include "Scale.h"
#include "Routing.h"
#include "Tonnetz.h"

#include "core/math/Math.h"
#include "core/utils/StringBuilder.h"

#include <array>
#include <bitset>
#include <cstdint>
#include <initializer_list>

class NoteSequence {
public:
    //----------------------------------------
    // Types
    //----------------------------------------

    typedef UnsignedValue<3> GateProbability;
    typedef SignedValue<4> GateOffset;
    typedef UnsignedValue<2> Retrigger;
    typedef UnsignedValue<3> RetriggerProbability;
    typedef UnsignedValue<3> Length;
    typedef SignedValue<4> LengthVariationRange;
    typedef UnsignedValue<3> LengthVariationProbability;
    typedef SignedValue<7> Note;
    typedef SignedValue<7> NoteVariationRange;
    typedef UnsignedValue<3> NoteVariationProbability;
    typedef UnsignedValue<7> Condition;

    static_assert(int(Types::Condition::Last) <= Condition::Max + 1, "Condition enum does not fit");

    // Tonnetz mode

    enum class Mode : uint8_t {
        Normal,
        Tonnetz,
        Last
    };

    static const char *modeName(Mode mode) {
        switch (mode) {
        case Mode::Normal:  return "Normal";
        case Mode::Tonnetz: return "Tonnetz";
        case Mode::Last:    break;
        }
        return nullptr;
    }

    // What a step makes the walk do. Values match the 2-bit step storage:
    // an untouched step is None.
    enum class StepMove : uint8_t {
        None = 0,
        P = 1,
        L = 2,
        R = 3,
        Home = 4,   // go back to the home chord and start over, whatever the move source
        Last
    };

    static const char *stepMoveName(StepMove move) {
        switch (move) {
        case StepMove::None: return "None";
        case StepMove::P:    return "P";
        case StepMove::L:    return "L";
        case StepMove::R:    return "R";
        case StepMove::Home: return "H";
        case StepMove::Last: break;
        }
        return nullptr;
    }

    // The Tonnetz transform a StepMove names; None and Home have no transform (Home is handled
    // by the engine, which resets the walk rather than applying a move).
    static Tonnetz::Move toTonnetzMove(StepMove move) {
        return (move == StepMove::None || move == StepMove::Home) ?
            Tonnetz::Move::Last : Tonnetz::Move(int(move) - 1);
    }

    // What decides the move of each step.
    enum class TonnetzMoveSource : uint8_t {
        Steps,
        Random,
        CvIn1, CvIn2, CvIn3, CvIn4,
        CvOut1, CvOut2, CvOut3, CvOut4, CvOut5, CvOut6, CvOut7, CvOut8,
        Last
    };

    // How a CV move source is read.
    enum class TonnetzCvRead : uint8_t {
        Level,
        Slope,
        Last
    };

    static const char *tonnetzCvReadName(TonnetzCvRead cvRead) {
        switch (cvRead) {
        case TonnetzCvRead::Level:  return "Level";
        case TonnetzCvRead::Slope:  return "Slope";
        case TonnetzCvRead::Last:   break;
        }
        return nullptr;
    }

    // What makes a move: the sequence's gates, or a trigger. Trigger advance
    // ignores the transport.
    enum class TonnetzAdvance : uint8_t {
        Sequence,
        CvIn1, CvIn2, CvIn3, CvIn4,
        Track1, Track2, Track3, Track4, Track5, Track6, Track7, Track8,
        Last
    };

    typedef UnsignedValue<5> TonnetzBuffer;     // tenths of a volt, 0.0 to 3.1 V
    static constexpr int TonnetzSplitMax = 50;  // tenths of a volt, -5.0 to +5.0 V
    static constexpr int TonnetzSplitDefault = -30;
    static constexpr int TonnetzWeightMax = 20;      // stored weight, displayed x5 %
    static constexpr int TonnetzWeightDefault = 20;  // equal weightings
    static constexpr int TonnetzDistanceMax = 8;
    // home octave numbers as on the Tonnetz page: 0 V is C4, so -1 to 8 is -5 V to +5 V
    static constexpr int TonnetzHomeOctaveMin = -1;
    static constexpr int TonnetzHomeOctaveMax = 8;
    static constexpr int TonnetzHomeOctaveDefault = 4;
    static constexpr int TonnetzRangeMax = 9;       // octaves down or up from home
    static constexpr int TonnetzRangeDefault = 1;

    static_assert(int(Mode::Last) <= 2, "Mode does not fit");
    static_assert(int(Tonnetz::Grid::Last) <= 8, "Tonnetz::Grid does not fit");
    static_assert(int(Tonnetz::StartChord::Last) <= 2, "Tonnetz::StartChord does not fit");
    static_assert(int(TonnetzMoveSource::Last) <= 16, "TonnetzMoveSource does not fit");
    static_assert(int(TonnetzCvRead::Last) <= 2, "TonnetzCvRead does not fit");
    static_assert(int(TonnetzAdvance::Last) <= 16, "TonnetzAdvance does not fit");
    static_assert(int(StepMove::Last) <= 8, "StepMove does not fit");

    enum class Layer {
        Gate,
        GateProbability,
        GateOffset,
        Slide,
        Retrigger,
        RetriggerProbability,
        Length,
        LengthVariationRange,
        LengthVariationProbability,
        Note,
        NoteVariationRange,
        NoteVariationProbability,
        Condition,
        TonnetzMove,
        Last
    };

    static const char *layerName(Layer layer) {
        switch (layer) {
        case Layer::Gate:                       return "GATE";
        case Layer::GateProbability:            return "GATE PROB";
        case Layer::GateOffset:                 return "GATE OFFSET";
        case Layer::Slide:                      return "SLIDE";
        case Layer::Retrigger:                  return "RETRIG";
        case Layer::RetriggerProbability:       return "RETRIG PROB";
        case Layer::Length:                     return "LENGTH";
        case Layer::LengthVariationRange:       return "LENGTH RANGE";
        case Layer::LengthVariationProbability: return "LENGTH PROB";
        case Layer::Note:                       return "NOTE";
        case Layer::NoteVariationRange:         return "NOTE RANGE";
        case Layer::NoteVariationProbability:   return "NOTE PROB";
        case Layer::Condition:                  return "CONDITION";
        case Layer::TonnetzMove:                return "MOVE";
        case Layer::Last:                       break;
        }
        return nullptr;
    }

    static Types::LayerRange layerRange(Layer layer);
    static int layerDefaultValue(Layer layer);

    class Step {
    public:
        //----------------------------------------
        // Properties
        //----------------------------------------

        // gate

        bool gate() const { return _data0.gate ? true : false; }
        void setGate(bool gate) { _data0.gate = gate; }
        void toggleGate() { setGate(!gate()); }

        // gateProbability

        int gateProbability() const { return _data0.gateProbability; }
        void setGateProbability(int gateProbability) {
            _data0.gateProbability = GateProbability::clamp(gateProbability);
        }

        // gateOffset

        int gateOffset() const { return GateOffset::Min + _data1.gateOffset; }
        void setGateOffset(int gateOffset) {
            // TODO: allow negative gate delay in the future
            _data1.gateOffset = std::max(0, GateOffset::clamp(gateOffset)) - GateOffset::Min;
        }

        // slide

        bool slide() const { return _data0.slide ? true : false; }
        void setSlide(bool slide) {
            _data0.slide = slide;
        }
        void toggleSlide() {
            setSlide(!slide());
        }

        // retrigger

        int retrigger() const { return _data1.retrigger; }
        void setRetrigger(int retrigger) {
            _data1.retrigger = Retrigger::clamp(retrigger);
        }

        // retriggerProbability

        int retriggerProbability() const { return _data1.retriggerProbability; }
        void setRetriggerProbability(int retriggerProbability) {
            _data1.retriggerProbability = RetriggerProbability::clamp(retriggerProbability);
        }

        // length

        int length() const { return _data0.length; }
        void setLength(int length) {
            _data0.length = Length::clamp(length);
        }

        // lengthVariationRange

        int lengthVariationRange() const { return LengthVariationRange::Min + _data0.lengthVariationRange; }
        void setLengthVariationRange(int lengthVariationRange) {
            _data0.lengthVariationRange = LengthVariationRange::clamp(lengthVariationRange) - LengthVariationRange::Min;
        }

        // lengthVariationProbability

        int lengthVariationProbability() const { return _data0.lengthVariationProbability; }
        void setLengthVariationProbability(int lengthVariationProbability) {
            _data0.lengthVariationProbability = LengthVariationProbability::clamp(lengthVariationProbability);
        }

        // note

        int note() const { return Note::Min + _data0.note; }
        void setNote(int note) {
            _data0.note = Note::clamp(note) - Note::Min;
        }

        // noteVariationRange

        int noteVariationRange() const { return NoteVariationRange::Min + _data0.noteVariationRange; }
        void setNoteVariationRange(int noteVariationRange) {
            _data0.noteVariationRange = NoteVariationRange::clamp(noteVariationRange) - NoteVariationRange::Min;
        }

        // noteVariationProbability

        int noteVariationProbability() const { return _data0.noteVariationProbability; }
        void setNoteVariationProbability(int noteVariationProbability) {
            _data0.noteVariationProbability = NoteVariationProbability::clamp(noteVariationProbability);
        }

        // condition

        Types::Condition condition() const { return Types::Condition(int(_data1.condition)); }
        void setCondition(Types::Condition condition) {
            _data1.condition = int(ModelUtils::clampedEnum(condition));
        }

        // tonnetzMove: stored as 0 None, 1 P, 2 L, 3 R. An untouched step is None.

        StepMove tonnetzMove() const {
            int raw = _data1.tonnetzMove;
            return raw < int(StepMove::Last) ? StepMove(raw) : StepMove::None;
        }
        void setTonnetzMove(StepMove move) {
            _data1.tonnetzMove = int(ModelUtils::clampedEnum(move));
        }

        // As a layer value: 0 to 3.
        int tonnetzMoveValue() const {
            return int(tonnetzMove());
        }
        void setTonnetzMoveValue(int value) {
            setTonnetzMove(StepMove(clamp(value, 0, int(StepMove::Home))));
        }

        int layerValue(Layer layer) const;
        void setLayerValue(Layer layer, int value);

        //----------------------------------------
        // Methods
        //----------------------------------------

        Step() { clear(); }

        void clear();

        void write(VersionedSerializedWriter &writer) const;
        void read(VersionedSerializedReader &reader);

        bool operator==(const Step &other) const {
            return _data0.raw == other._data0.raw && _data1.raw == other._data1.raw;
        }

        bool operator!=(const Step &other) const {
            return !(*this == other);
        }

    private:
        union {
            uint32_t raw;
            BitField<uint32_t, 0, 1> gate;
            BitField<uint32_t, 1, 1> slide;
            BitField<uint32_t, 2, GateProbability::Bits> gateProbability;
            BitField<uint32_t, 5, Length::Bits> length;
            BitField<uint32_t, 8, LengthVariationRange::Bits> lengthVariationRange;
            BitField<uint32_t, 12, LengthVariationProbability::Bits> lengthVariationProbability;
            BitField<uint32_t, 15, Note::Bits> note;
            BitField<uint32_t, 22, NoteVariationRange::Bits> noteVariationRange;
            BitField<uint32_t, 29, NoteVariationProbability::Bits> noteVariationProbability;
        } _data0;
        union {
            uint32_t raw;
            BitField<uint32_t, 0, Retrigger::Bits> retrigger;
            BitField<uint32_t, 2, RetriggerProbability::Bits> retriggerProbability;
            BitField<uint32_t, 5, GateOffset::Bits> gateOffset;
            BitField<uint32_t, 9, Condition::Bits> condition;
            BitField<uint32_t, 16, 3> tonnetzMove;
            // 13 bits left
        } _data1;
    };

    typedef std::array<Step, CONFIG_STEP_COUNT> StepArray;

    //----------------------------------------
    // Properties
    //----------------------------------------

    // trackIndex

    int trackIndex() const { return _trackIndex; }

    // scale

    int scale() const { return _scale.get(isRouted(Routing::Target::Scale)); }
    void setScale(int scale, bool routed = false) {
        _scale.set(clamp(scale, -1, Scale::Count - 1), routed);
    }

    int indexedScale() const { return scale() + 1; }
    void setIndexedScale(int index) {
        setScale(index - 1);
    }

    void editScale(int value, bool shift) {
        if (!isRouted(Routing::Target::Scale)) {
            setScale(scale() + value);
        }
    }

    void printScale(StringBuilder &str) const {
        printRouted(str, Routing::Target::Scale);
        str(scale() < 0 ? "Default" : Scale::name(scale()));
    }

    const Scale &selectedScale(int defaultScale) const {
        return Scale::get(scale() < 0 ? defaultScale : scale());
    }

    // rootNote

    int rootNote() const { return _rootNote.get(isRouted(Routing::Target::RootNote)); }
    void setRootNote(int rootNote, bool routed = false) {
        _rootNote.set(clamp(rootNote, -1, 11), routed);
    }

    int indexedRootNote() const { return rootNote() + 1; }
    void setIndexedRootNote(int index) {
        setRootNote(index - 1);
    }

    void editRootNote(int value, bool shift) {
        if (!isRouted(Routing::Target::RootNote)) {
            setRootNote(rootNote() + value);
        }
    }

    void printRootNote(StringBuilder &str) const {
        printRouted(str, Routing::Target::RootNote);
        if (rootNote() < 0) {
            str("Default");
        } else {
            Types::printNote(str, rootNote());
        }
    }

    int selectedRootNote(int defaultRootNote) const {
        return rootNote() < 0 ? defaultRootNote : rootNote();
    }

    // divisor

    int divisor() const { return _divisor.get(isRouted(Routing::Target::Divisor)); }
    void setDivisor(int divisor, bool routed = false) {
        _divisor.set(ModelUtils::clampDivisor(divisor), routed);
    }

    int indexedDivisor() const { return ModelUtils::divisorToIndex(divisor()); }
    void setIndexedDivisor(int index) {
        int divisor = ModelUtils::indexToDivisor(index);
        if (divisor > 0) {
            setDivisor(divisor);
        }
    }

    void editDivisor(int value, bool shift) {
        if (!isRouted(Routing::Target::Divisor)) {
            setDivisor(ModelUtils::adjustedByDivisor(divisor(), value, shift));
        }
    }

    void printDivisor(StringBuilder &str) const {
        printRouted(str, Routing::Target::Divisor);
        ModelUtils::printDivisor(str, divisor());
    }

    // resetMeasure

    int resetMeasure() const { return _resetMeasure; }
    void setResetMeasure(int resetMeasure) {
        _resetMeasure = clamp(resetMeasure, 0, 128);
    }

    void editResetMeasure(int value, bool shift) {
        setResetMeasure(ModelUtils::adjustedByPowerOfTwo(resetMeasure(), value, shift));
    }

    void printResetMeasure(StringBuilder &str) const {
        if (resetMeasure() == 0) {
            str("off");
        } else {
            str("%d %s", resetMeasure(), resetMeasure() > 1 ? "bars" : "bar");
        }
    }

    // runMode

    Types::RunMode runMode() const { return _runMode.get(isRouted(Routing::Target::RunMode)); }
    void setRunMode(Types::RunMode runMode, bool routed = false) {
        _runMode.set(ModelUtils::clampedEnum(runMode), routed);
    }

    void editRunMode(int value, bool shift) {
        if (!isRouted(Routing::Target::RunMode)) {
            setRunMode(ModelUtils::adjustedEnum(runMode(), value));
        }
    }

    void printRunMode(StringBuilder &str) const {
        printRouted(str, Routing::Target::RunMode);
        str(Types::runModeName(runMode()));
    }

    // firstStep

    int firstStep() const {
        return _firstStep.get(isRouted(Routing::Target::FirstStep));
    }

    void setFirstStep(int firstStep, bool routed = false) {
        _firstStep.set(clamp(firstStep, 0, lastStep()), routed);
    }

    void editFirstStep(int value, bool shift) {
        if (shift) {
            offsetFirstAndLastStep(value);
        } else if (!isRouted(Routing::Target::FirstStep)) {
            setFirstStep(firstStep() + value);
        }
    }

    void printFirstStep(StringBuilder &str) const {
        printRouted(str, Routing::Target::FirstStep);
        str("%d", firstStep() + 1);
    }

    // lastStep

    int lastStep() const {
        // make sure last step is always >= first step even if stored value is invalid (due to routing changes)
        return std::max(firstStep(), int(_lastStep.get(isRouted(Routing::Target::LastStep))));
    }

    void setLastStep(int lastStep, bool routed = false) {
        _lastStep.set(clamp(lastStep, firstStep(), CONFIG_STEP_COUNT - 1), routed);
    }

    void editLastStep(int value, bool shift) {
        if (shift) {
            offsetFirstAndLastStep(value);
        } else if (!isRouted(Routing::Target::LastStep)) {
            setLastStep(lastStep() + value);
        }
    }

    void printLastStep(StringBuilder &str) const {
        printRouted(str, Routing::Target::LastStep);
        str("%d", lastStep() + 1);
    }

    // mode

    Mode mode() const { return bool(_tonnetz.mode) ? Mode::Tonnetz : Mode::Normal; }
    void setMode(Mode mode) { _tonnetz.mode = int(ModelUtils::clampedEnum(mode)); }
    bool isTonnetz() const { return mode() == Mode::Tonnetz; }

    void editMode(int value, bool shift) {
        setMode(ModelUtils::adjustedEnum(mode(), value));
    }

    void printMode(StringBuilder &str) const {
        str(modeName(mode()));
    }

    // tonnetzGrid

    Tonnetz::Grid tonnetzGrid() const { return ModelUtils::clampedEnum(Tonnetz::Grid(int(_tonnetz.grid))); }
    void setTonnetzGrid(Tonnetz::Grid grid) { _tonnetz.grid = int(ModelUtils::clampedEnum(grid)); }

    void editTonnetzGrid(int value, bool shift) {
        setTonnetzGrid(ModelUtils::adjustedEnum(tonnetzGrid(), value));
    }

    void printTonnetzGrid(StringBuilder &str) const {
        str(Tonnetz::gridName(tonnetzGrid()));
    }

    // tonnetzStartChord

    Tonnetz::StartChord tonnetzStartChord() const { return bool(_tonnetz.startChord) ? Tonnetz::StartChord::Minor : Tonnetz::StartChord::Major; }
    void setTonnetzStartChord(Tonnetz::StartChord startChord) { _tonnetz.startChord = int(ModelUtils::clampedEnum(startChord)); }

    void editTonnetzStartChord(int value, bool shift) {
        setTonnetzStartChord(ModelUtils::adjustedEnum(tonnetzStartChord(), value));
    }

    void printTonnetzStartChord(StringBuilder &str) const {
        str(Tonnetz::startChordName(tonnetzStartChord()));
    }

    // tonnetzMoveSource

    TonnetzMoveSource tonnetzMoveSource() const { return ModelUtils::clampedEnum(TonnetzMoveSource(int(_tonnetz.moveSource))); }
    void setTonnetzMoveSource(TonnetzMoveSource source) { _tonnetz.moveSource = int(ModelUtils::clampedEnum(source)); }

    void editTonnetzMoveSource(int value, bool shift) {
        setTonnetzMoveSource(ModelUtils::adjustedEnum(tonnetzMoveSource(), value));
    }

    void printTonnetzMoveSource(StringBuilder &str) const {
        auto source = tonnetzMoveSource();
        if (source == TonnetzMoveSource::Steps) {
            str("Steps");
        } else if (source == TonnetzMoveSource::Random) {
            str("Random");
        } else if (source <= TonnetzMoveSource::CvIn4) {
            str("CV In %d", int(source) - int(TonnetzMoveSource::CvIn1) + 1);
        } else {
            str("CV Out %d", int(source) - int(TonnetzMoveSource::CvOut1) + 1);
        }
    }

    // tonnetzDistance (1 to 8, used by Random)

    int tonnetzDistance() const { return _tonnetzExtra.distance + 1; }
    void setTonnetzDistance(int distance) { _tonnetzExtra.distance = clamp(distance, 1, TonnetzDistanceMax) - 1; }

    void editTonnetzDistance(int value, bool shift) {
        setTonnetzDistance(tonnetzDistance() + value);
    }

    void printTonnetzDistance(StringBuilder &str) const {
        str("%d", tonnetzDistance());
    }

    // tonnetzCvRead

    TonnetzCvRead tonnetzCvRead() const { return bool(_tonnetz.cvRead) ? TonnetzCvRead::Slope : TonnetzCvRead::Level; }
    void setTonnetzCvRead(TonnetzCvRead cvRead) { _tonnetz.cvRead = int(ModelUtils::clampedEnum(cvRead)); }

    void editTonnetzCvRead(int value, bool shift) {
        setTonnetzCvRead(ModelUtils::adjustedEnum(tonnetzCvRead(), value));
    }

    void printTonnetzCvRead(StringBuilder &str) const {
        str(tonnetzCvReadName(tonnetzCvRead()));
    }

    // tonnetzBuffer (tenths of a volt, used by Level): the None region around 0 V

    int tonnetzBuffer() const { return _tonnetz.buffer; }
    void setTonnetzBuffer(int buffer) { _tonnetz.buffer = TonnetzBuffer::clamp(buffer); }
    float tonnetzBufferVolts() const { return tonnetzBuffer() * 0.1f; }

    void editTonnetzBuffer(int value, bool shift) {
        setTonnetzBuffer(tonnetzBuffer() + value * (shift ? 10 : 1));
    }

    void printTonnetzBuffer(StringBuilder &str) const {
        str("%.1f V", tonnetzBufferVolts());
    }

    // tonnetzSplit (tenths of a volt, used by Level): the voltage the L region ends at,
    // on either side of the buffer. Never clamped against the buffer.

    int tonnetzSplit() const { return _tonnetzSplit; }
    void setTonnetzSplit(int split) { _tonnetzSplit = clamp(split, -TonnetzSplitMax, TonnetzSplitMax); }
    float tonnetzSplitVolts() const { return tonnetzSplit() * 0.1f; }

    void editTonnetzSplit(int value, bool shift) {
        setTonnetzSplit(tonnetzSplit() + value * (shift ? 10 : 1));
    }

    void printTonnetzSplit(StringBuilder &str) const {
        str("%.1f V", tonnetzSplitVolts());
    }

    // tonnetzWeightP, tonnetzWeightL, tonnetzWeightR: the Random source's weightings,
    // 0 to 100 % in 5 % steps, normalized by their sum; all zero is uniform.

    int tonnetzWeightP() const { return int(_tonnetzWeights.weightP) * 5; }
    int tonnetzWeightL() const { return int(_tonnetzWeights.weightL) * 5; }
    int tonnetzWeightR() const { return int(_tonnetzWeights.weightR) * 5; }

    void setTonnetzWeightP(int percent) { _tonnetzWeights.weightP = weightToRaw(percent); }
    void setTonnetzWeightL(int percent) { _tonnetzWeights.weightL = weightToRaw(percent); }
    void setTonnetzWeightR(int percent) { _tonnetzWeights.weightR = weightToRaw(percent); }

    void editTonnetzWeightP(int value, bool shift) {
        setTonnetzWeightP(tonnetzWeightP() + value * (shift ? 25 : 5));
    }
    void editTonnetzWeightL(int value, bool shift) {
        setTonnetzWeightL(tonnetzWeightL() + value * (shift ? 25 : 5));
    }
    void editTonnetzWeightR(int value, bool shift) {
        setTonnetzWeightR(tonnetzWeightR() + value * (shift ? 25 : 5));
    }

    void printTonnetzWeightP(StringBuilder &str) const {
        str("%d %%", tonnetzWeightP());
    }
    void printTonnetzWeightL(StringBuilder &str) const {
        str("%d %%", tonnetzWeightL());
    }
    void printTonnetzWeightR(StringBuilder &str) const {
        str("%d %%", tonnetzWeightR());
    }

    static uint8_t weightToRaw(int percent) {
        return uint8_t((clamp(percent, 0, TonnetzWeightMax * 5) + 2) / 5);
    }

    // tonnetzHomeOctave: the octave of the root note the walk starts on. Octave 4 puts the root
    // at 0 V, before the track's octave and transpose.

    int tonnetzHomeOctave() const { return _tonnetzHome + TonnetzHomeOctaveMin; }
    void setTonnetzHomeOctave(int octave) {
        _tonnetzHome = clamp(octave, TonnetzHomeOctaveMin, TonnetzHomeOctaveMax) - TonnetzHomeOctaveMin;
    }

    void editTonnetzHomeOctave(int value, bool shift) {
        setTonnetzHomeOctave(tonnetzHomeOctave() + value);
    }

    // shows the home note, e.g. C3
    void printTonnetzHome(StringBuilder &str, int projectRootNote) const {
        Types::printNote(str, selectedRootNote(projectRootNote));
        str("%d", tonnetzHomeOctave());
    }

    // tonnetzRangeDown, tonnetzRangeUp: whole octaves the walk may use below and above the home
    // octave. 0 and 0 keep it from the home note up to the note an octave above.

    int tonnetzRangeDown() const { return _tonnetzRange.down; }
    void setTonnetzRangeDown(int octaves) { _tonnetzRange.down = clamp(octaves, 0, TonnetzRangeMax); }

    int tonnetzRangeUp() const { return _tonnetzRange.up; }
    void setTonnetzRangeUp(int octaves) { _tonnetzRange.up = clamp(octaves, 0, TonnetzRangeMax); }

    void editTonnetzRangeDown(int value, bool shift) {
        setTonnetzRangeDown(tonnetzRangeDown() + value);
    }

    void editTonnetzRangeUp(int value, bool shift) {
        setTonnetzRangeUp(tonnetzRangeUp() + value);
    }

    void printTonnetzRangeDown(StringBuilder &str) const {
        str("%d oct", tonnetzRangeDown());
    }

    void printTonnetzRangeUp(StringBuilder &str) const {
        str("%d oct", tonnetzRangeUp());
    }

    // tonnetzAdvance

    TonnetzAdvance tonnetzAdvance() const { return ModelUtils::clampedEnum(TonnetzAdvance(int(_tonnetzExtra.advance))); }
    void setTonnetzAdvance(TonnetzAdvance advance) { _tonnetzExtra.advance = int(ModelUtils::clampedEnum(advance)); }

    // a track cannot advance itself: its own gate is skipped
    void editTonnetzAdvance(int value, bool shift) {
        auto advance = ModelUtils::adjustedEnum(tonnetzAdvance(), value);
        if (isOwnTrack(advance)) {
            advance = ModelUtils::adjustedEnum(advance, value > 0 ? 1 : -1);
            if (isOwnTrack(advance)) {
                advance = tonnetzAdvance();
            }
        }
        setTonnetzAdvance(advance);
    }

    bool isOwnTrack(TonnetzAdvance advance) const {
        return advance >= TonnetzAdvance::Track1 && int(advance) - int(TonnetzAdvance::Track1) == _trackIndex;
    }

    void printTonnetzAdvance(StringBuilder &str) const {
        auto advance = tonnetzAdvance();
        if (advance == TonnetzAdvance::Sequence) {
            str("Sequence");
        } else if (advance <= TonnetzAdvance::CvIn4) {
            str("CV In %d", int(advance) - int(TonnetzAdvance::CvIn1) + 1);
        } else {
            str("Track %d", int(advance) - int(TonnetzAdvance::Track1) + 1);
        }
    }

    // steps

    const StepArray &steps() const { return _steps; }
          StepArray &steps()       { return _steps; }

    const Step &step(int index) const { return _steps[index]; }
          Step &step(int index)       { return _steps[index]; }

    //----------------------------------------
    // Routing
    //----------------------------------------

    inline bool isRouted(Routing::Target target) const { return Routing::isRouted(target, _trackIndex); }
    inline void printRouted(StringBuilder &str, Routing::Target target) const { Routing::printRouted(str, target, _trackIndex); }
    void writeRouted(Routing::Target target, int intValue, float floatValue);

    //----------------------------------------
    // Methods
    //----------------------------------------

    NoteSequence() { clear(); }

    void clear();
    void clearSteps();
    void clearTonnetzSettings();
    void clearTonnetzRange();

    bool isEdited() const;

    void setGates(std::initializer_list<int> gates);
    void setNotes(std::initializer_list<int> notes);

    void shiftSteps(const std::bitset<CONFIG_STEP_COUNT> &selected, int direction);

    void duplicateSteps();

    void write(VersionedSerializedWriter &writer) const;
    void read(VersionedSerializedReader &reader);

private:
    void setTrackIndex(int trackIndex) { _trackIndex = trackIndex; }

    void setTonnetzWeightsDefault();

    void offsetFirstAndLastStep(int value) {
        value = clamp(value, -firstStep(), CONFIG_STEP_COUNT - 1 - lastStep());
        if (value > 0) {
            editLastStep(value, false);
            editFirstStep(value, false);
        } else {
            editFirstStep(value, false);
            editLastStep(value, false);
        }
    }

    int8_t _trackIndex = -1;
    Routable<int8_t> _scale;
    Routable<int8_t> _rootNote;
    uint8_t _tonnetzHome;                           // Tonnetz home octave, stored minus TonnetzHomeOctaveMin (in what was padding)
    Routable<uint16_t> _divisor;
    uint8_t _resetMeasure;
    Routable<Types::RunMode> _runMode;
    Routable<uint8_t> _firstStep;
    Routable<uint8_t> _lastStep;
    // Tonnetz range, in what was padding
    union {
        uint8_t raw;
        BitField<uint8_t, 0, 4> down;               // octaves below the home octave
        BitField<uint8_t, 4, 4> up;                 // octaves above the home octave
    } _tonnetzRange;

    StepArray _steps;

    uint8_t _edited;

    // Tonnetz settings, packed into what was padding.
    union {
        uint8_t raw;
        BitField<uint8_t, 0, 3> distance;           // 1 to 8, stored minus 1
        BitField<uint8_t, 3, 4> advance;            // TonnetzAdvance
        // 1 bit left
    } _tonnetzExtra;
    union {
        uint16_t raw;
        BitField<uint16_t, 0, 1> mode;              // Mode
        BitField<uint16_t, 1, 3> grid;              // Tonnetz::Grid
        BitField<uint16_t, 4, 1> startChord;        // Tonnetz::StartChord
        BitField<uint16_t, 5, 4> moveSource;        // TonnetzMoveSource
        BitField<uint16_t, 9, 1> cvRead;            // TonnetzCvRead
        BitField<uint16_t, 10, TonnetzBuffer::Bits> buffer;
        // 1 bit left
    } _tonnetz;
    union {
        uint16_t raw;
        BitField<uint16_t, 0, 5> weightP;           // 0 to TonnetzWeightMax, displayed x5 %
        BitField<uint16_t, 5, 5> weightL;
        BitField<uint16_t, 10, 5> weightR;
        // 1 bit left
    } _tonnetzWeights;
    int8_t _tonnetzSplit;                           // tenths of a volt, -5.0 to +5.0 V

    friend class NoteTrack;
    friend class ClipBoard;
};
