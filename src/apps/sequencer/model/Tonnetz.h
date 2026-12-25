#pragma once

#include <cstdint>

// Tonnetz walk: a three-note chord that moves one note per move.
//
// Chromatic grid: the chord is a major or minor triad, stored as
// (root, third, fifth) in semitones from the sequence root.
// Keyed grids: the chord is an open shape built from the seven notes of a
// scale, stored as (root, fifth, top) in scale steps, where top is the
// seventh or the sixth.
//
// Each chord also has a position (i, k) on the grid, used for drawing.
// Right is i + 1, up-right is k + 1. Every spot on a grid always sounds at
// the same pitch (see spotNote()), and the move rules keep each stored note
// on its spot.
//
// No firmware dependencies.
class Tonnetz {
public:
    enum class Grid : uint8_t {
        Chromatic,
        Major,
        Minor,
        Dorian,
        Phrygian,
        Last
    };

    enum class StartChord : uint8_t {
        Major,
        Minor,
        Last
    };

    // Values match the 2-bit step storage: an untouched step is Back.
    enum class Direction : uint8_t {
        Back    = 0,    // the same move again, which undoes the last one
        Plus    = 1,    // the next move in the order P, L, R
        Minus   = 2,    // the previous move in the order
        Last
    };

    enum class Move : uint8_t {
        P,
        L,
        R,
        Last
    };

    static const char *gridName(Grid grid) {
        switch (grid) {
        case Grid::Chromatic:   return "Chromatic";
        case Grid::Major:       return "Major";
        case Grid::Minor:       return "Minor";
        case Grid::Dorian:      return "Dorian";
        case Grid::Phrygian:    return "Phrygian";
        case Grid::Last:        break;
        }
        return nullptr;
    }

    static const char *startChordName(StartChord startChord) {
        switch (startChord) {
        case StartChord::Major: return "Major";
        case StartChord::Minor: return "Minor";
        case StartChord::Last:  break;
        }
        return nullptr;
    }

    // Moves that would put a note past this many semitones from 0 V
    // (+-5 V) are refused.
    static constexpr int EdgeSemitones = 60;

    // Role indices into the chord.
    // Chromatic: Root, Middle = third, Top = fifth.
    // Keyed:     Root, Middle = fifth, Top = seventh or sixth.
    enum Role { Root = 0, Middle = 1, Top = 2 };

    Tonnetz() { reset(Grid::Chromatic, StartChord::Major); }

    // Returns to the start chord at position (0, 0), as if the last move was R.
    // The start chord only applies to the Chromatic grid.
    void reset(Grid grid, StartChord startChord) {
        _grid = grid;
        _lastMove = Move::R;
        _i = 0;
        _k = 0;
        if (grid == Grid::Chromatic) {
            _minor = startChord == StartChord::Minor;
            _notes[Root] = 0;
            _notes[Middle] = _minor ? 3 : 4;
            _notes[Top] = 7;
        } else {
            _minor = false;
            _notes[Root] = 0;
            _notes[Middle] = 4;
            _notes[Top] = 6;
        }
        // Nothing has moved yet: report the root.
        _moved = Root;
    }

    static Move moveForDirection(Move lastMove, Direction direction) {
        int last = int(lastMove);
        switch (direction) {
        case Direction::Plus:   return Move((last + 1) % 3);
        case Direction::Minus:  return Move((last + 2) % 3);
        case Direction::Back:
        case Direction::Last:   break;
        }
        return lastMove;
    }

    // Where the sequence root sits for output and the edge check.
    // semitones: root note + 12 * octave, plus transpose on the Chromatic grid.
    // steps: transpose on keyed grids, in scale steps, so notes stay in key.
    struct Offset {
        int semitones;
        int steps;
    };

    static Offset makeOffset(Grid grid, int rootNote, int octave, int transpose) {
        bool keyed = grid != Grid::Chromatic;
        return { rootNote + 12 * octave + (keyed ? 0 : transpose), keyed ? transpose : 0 };
    }

    // Makes the move the direction asks for. The move is refused if the moved
    // note, after the offset, would pass +-EdgeSemitones. A refused move
    // changes nothing, including the last move.
    // Returns true if the move was made.
    bool move(Direction direction, Offset offset) {
        return applyMove(moveForDirection(_lastMove, direction), offset);
    }

    bool move(Direction direction, int offsetSemitones = 0) {
        return move(direction, Offset { offsetSemitones, 0 });
    }

    bool applyMove(Move move, Offset offset) {
        Tonnetz next = *this;
        next.applyMoveUnchecked(move);
        int semitones = next.outputSemitones(next._moved, offset);
        if (semitones < -EdgeSemitones || semitones > EdgeSemitones) {
            return false;
        }
        *this = next;
        return true;
    }

    // Output pitch of a role in semitones from 0 V.
    int outputSemitones(int role, Offset offset) const {
        return toSemitones(_grid, _notes[role] + (isKeyed() ? offset.steps : 0)) + offset.semitones;
    }

    // Moves the chord by whole octaves until every note, after the offset, is
    // within +-EdgeSemitones. Used when the offset changes under the walk.
    // A chord spans less than an octave, so it always fits.
    // Returns the number of octaves moved.
    int fold(Offset offset) {
        int lowest = outputSemitones(Root, offset);
        int highest = lowest;
        for (int role = Middle; role <= Top; ++role) {
            int semitones = outputSemitones(role, offset);
            lowest = semitones < lowest ? semitones : lowest;
            highest = semitones > highest ? semitones : highest;
        }
        int octaves = 0;
        if (highest > EdgeSemitones) {
            octaves = -((highest - EdgeSemitones + 11) / 12);
        } else if (lowest < -EdgeSemitones) {
            octaves = (-EdgeSemitones - lowest + 11) / 12;
        }
        if (octaves != 0) {
            shiftOctaves(octaves);
        }
        return octaves;
    }

    // Moves the chord by whole octaves to the same chord on another part of
    // the grid. Shape, last move and moved role stay the same.
    void shiftOctaves(int octaves) {
        int notes = octaves * (isKeyed() ? 7 : 12);
        for (int role = Root; role <= Top; ++role) {
            _notes[role] += notes;
        }
        if (isKeyed()) {
            // 5 * 1 + 4 * 4 = 21: seven scale steps in spotNote()
            _i += octaves;
            _k += 4 * octaves;
        } else {
            _i -= 12 * octaves;
        }
    }

    Grid grid() const { return _grid; }
    bool isKeyed() const { return _grid != Grid::Chromatic; }

    // Minor triad (Chromatic) or sixth shape (keyed).
    bool isMinor() const { return _minor; }

    Move lastMove() const { return _lastMove; }

    // Stored note value for a role: semitones (Chromatic) or scale steps (keyed).
    int note(int role) const { return _notes[role]; }

    // Note for a role in semitones from the sequence root.
    int noteSemitones(int role) const { return toSemitones(_grid, _notes[role]); }

    // Role holding the note that changed in the last move.
    int movedRole() const { return _moved; }
    int movedNoteSemitones() const { return noteSemitones(_moved); }

    // Grid position of the chord.
    int32_t i() const { return _i; }
    int32_t k() const { return _k; }

    // Grid position of the spot that holds a role.
    void rolePosition(int role, int32_t &i, int32_t &k) const {
        i = _i;
        k = _k;
        switch (role) {
        case Root:   break;
        case Middle: if (isKeyed()) { i += 1; } else if (_minor) { i += 1; k -= 1; } else { k += 1; } break;
        case Top:    if (isKeyed()) { if (_minor) { i += 1; k -= 1; } else { k += 1; } } else { i += 1; } break;
        }
    }

    // Stored note value of a grid spot: semitones (Chromatic) or scale
    // steps (keyed), from the sequence root.
    static int spotNote(Grid grid, int32_t i, int32_t k) {
        int c = floorMod(i - k, 3);
        if (grid == Grid::Chromatic) {
            static const int8_t offsets[3] = { 0, 8, 4 };
            return offsets[c] - i;
        } else {
            static const int8_t offsets[3] = { 0, 7, 14 };
            return (5 * i + 4 * k + offsets[c]) / 3;
        }
    }

    // Converts a stored note value to semitones. Chromatic notes are already
    // semitones; keyed notes are scale steps.
    static int toSemitones(Grid grid, int value) {
        if (grid == Grid::Chromatic) {
            return value;
        }
        static const int8_t scales[4][7] = {
            { 0, 2, 4, 5, 7, 9, 11 },   // Major
            { 0, 2, 3, 5, 7, 8, 10 },   // Minor
            { 0, 2, 3, 5, 7, 9, 10 },   // Dorian
            { 0, 1, 3, 5, 7, 8, 10 },   // Phrygian
        };
        int scale = int(grid) - int(Grid::Major);
        return 12 * floorDiv(value, 7) + scales[scale][floorMod(value, 7)];
    }

    static int floorDiv(int a, int b) { return (a - floorMod(a, b)) / b; }
    static int floorMod(int a, int b) { int m = a % b; return m < 0 ? m + b : m; }

private:
    void applyMoveUnchecked(Move move) {
        int16_t root = _notes[Root];
        int16_t middle = _notes[Middle];
        int16_t top = _notes[Top];

        bool keyed = isKeyed();

        switch (move) {
        case Move::P:
            if (keyed) {
                _notes[Top] = top + (_minor ? 1 : -1);
                _moved = Top;
            } else {
                _notes[Middle] = middle + (_minor ? 1 : -1);
                _moved = Middle;
            }
            break;
        case Move::L:
            if (keyed) {
                if (!_minor) {
                    // root + 3; new chord = old top, moved note, old fifth
                    setNotes(top, root + 3, middle);
                    _moved = Middle;
                } else {
                    // fifth - 3; new chord = moved note, old top, old root
                    setNotes(middle - 3, top, root);
                    _moved = Root;
                }
            } else {
                if (!_minor) {
                    // root - 1; new chord = old third, old fifth, moved note
                    setNotes(middle, top, root - 1);
                    _moved = Top;
                } else {
                    // fifth + 1; new chord = moved note, old root, old third
                    setNotes(top + 1, root, middle);
                    _moved = Root;
                }
            }
            _k += _minor ? -1 : 1;
            break;
        case Move::R:
            if (keyed) {
                if (!_minor) {
                    // fifth - 2; new chord = moved note, old top, old root
                    setNotes(middle - 2, top, root);
                    _moved = Root;
                } else {
                    // root + 2; new chord = old top, moved note, old fifth
                    setNotes(top, root + 2, middle);
                    _moved = Middle;
                }
            } else {
                if (!_minor) {
                    // fifth + 2; new chord = moved note, old root, old third
                    setNotes(top + 2, root, middle);
                    _moved = Root;
                } else {
                    // root - 2; new chord = old third, old fifth, moved note
                    setNotes(middle, top, root - 2);
                    _moved = Top;
                }
            }
            if (_minor) {
                _i += 1;
                _k -= 1;
            } else {
                _i -= 1;
                _k += 1;
            }
            break;
        case Move::Last:
            return;
        }

        _minor = !_minor;
        _lastMove = move;
    }

    void setNotes(int root, int middle, int top) {
        _notes[Root] = root;
        _notes[Middle] = middle;
        _notes[Top] = top;
    }

    int32_t _i;
    int32_t _k;
    int16_t _notes[3];
    Grid _grid;
    Move _lastMove;
    bool _minor;
    uint8_t _moved;
};
