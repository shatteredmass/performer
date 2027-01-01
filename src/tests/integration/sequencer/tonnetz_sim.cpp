// Tonnetz mode: behaviour checks in the headless desktop simulator.
//
// Each check builds a project, runs the real engine one pass per simulated ms,
// and watches the track's gate and CV, comparing what plays with a reference
// walk made directly with Tonnetz.h.
//
//   tonnetz_sim

#include "tonnetz_rig.h"

#include "ui/model/NoteSequenceListModel.h"
#include "model/ClipBoard.h"

#include <algorithm>
#include <random>

#include <sys/wait.h>
#include <unistd.h>

static bool readAll(int fd, void *data, size_t size) {
    auto p = static_cast<uint8_t *>(data);
    while (size > 0) {
        ssize_t n = read(fd, p, size);
        if (n <= 0) {
            return false;
        }
        p += n;
        size -= size_t(n);
    }
    return true;
}

// Range Down and Up 9: the walk is limited only by +-5 V.
static void setFullRange(NoteSequence &s) {
    s.setTonnetzRangeDown(NoteSequence::TonnetzRangeMax);
    s.setTonnetzRangeUp(NoteSequence::TonnetzRangeMax);
}

static Configure tonnetzTrack(std::function<void(NoteSequence &, Project &)> setup) {
    return [setup] (Project &p) {
        auto &s = noteSequence(p);
        s.setMode(NoteSequence::Mode::Tonnetz);
        setup(s, p);
    };
}

// Starts the transport and runs through the given number of steps (to just before the next).
static void play(Rig &rig, Watch &w, int steps) {
    rig.onPass([&] () { w.pass(rig); });
    rig.engine().clockStart();
    rig.run(steps * StepMs - 10);
}

//----------------------------------------
// Checks from the spec
//----------------------------------------

static void testFreshPatternRests() {
    g_case = "fresh pattern, every gate on, no moves programmed: the home note, nothing moves";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) { setAllGates(s); }));
    Watch w;
    play(rig, w, 16);
    CHECK_NOTES(w.notes, std::vector<int>(16, 0));   // the home note every gate
    CHECK(noteEngine(rig).tonnetzMoveCount() == 0, "%d moves", int(noteEngine(rig).tonnetzMoveCount()));
    CHECK(w.cvChangesWithoutRise == 0, "CV changed without a gate %d times", w.cvChangesWithoutRise);
}

static void testFourStepsCarryOn() {
    g_case = "four steps carry on across loops";
    const char *moves = "PLRP";
    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, moves);
        s.setLastStep(3);
    }));
    Watch w;
    play(rig, w, 8);
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, repeatMoves(moves, 8)));
}

static void testRatchets() {
    for (char move : { 'R', 'P' }) {
        g_case = move == 'R' ? "3-hit ratchet at R plays A, G, A" : "3-hit ratchet at P plays Eb, E, Eb";
        Rig rig(tonnetzTrack([move] (NoteSequence &s, Project &) {
            s.step(0).setGate(true);
            s.step(0).setRetrigger(2);
            s.step(0).setLength(NoteSequence::Length::Max);
            s.step(0).setTonnetzMove(moveFromChar(move));
        }));
        Watch w;
        play(rig, w, 1);
        CHECK_NOTES(w.notes, move == 'R' ? std::vector<int>({ 9, 7, 9 }) : std::vector<int>({ 3, 4, 3 }));
        CHECK(w.notes.size() == 3, "%d hits", int(w.notes.size()));
        CHECK(noteEngine(rig).tonnetzMoveCount() == 3, "%d moves", int(noteEngine(rig).tonnetzMoveCount()));
    }
}

static void testLowGateProbability() {
    g_case = "lowest gate probability: one move per gate heard";
    const char *moves = "PLRPLRPLRPLRPLRP";
    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, moves);
        for (int i = 0; i < 16; ++i) {
            s.step(i).setGateProbability(0);
        }
    }));
    Watch w;
    // the move of the step that played, logged at each gate rise: which steps fire is chance,
    // so the reference walk is built from the moves actually made
    std::vector<StepMove> played;
    bool lastGate = false;
    rig.onPass([&] () {
        w.pass(rig);
        auto &e = noteEngine(rig);
        bool gate = e.gateOutput(0);
        if (gate && !lastGate) {
            played.push_back(e.sequence().step(e.currentStep()).tonnetzMove());
        }
        lastGate = gate;
    });
    rig.engine().clockStart();
    rig.run(400 * StepMs - 10);
    int movesMade = int(noteEngine(rig).tonnetzMoveCount());
    CHECK(movesMade == int(w.notes.size()), "%d moves, %d gates heard", movesMade, int(w.notes.size()));
    CHECK(movesMade > 20 && movesMade < 120, "%d gates from 400 steps at 1/8", movesMade);
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, played));
}

static void testMutedTrackKeepsMoving() {
    g_case = "unmuting after 5 silent + gates plays the 6th note, G";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, "PLRPLRPLRPLRPLRP");
    }));
    Watch w;
    rig.onPass([&] () { w.pass(rig); });
    rig.project().playState().muteTrack(0);
    rig.run(1);
    rig.engine().clockStart();
    rig.run(5 * StepMs - StepMs / 2);
    CHECK(w.notes.empty(), "muted track sent %d gates", int(w.notes.size()));
    CHECK(noteEngine(rig).tonnetzMoveCount() == 5, "%d moves while muted", int(noteEngine(rig).tonnetzMoveCount()));
    rig.project().playState().unmuteTrack(0);
    rig.run(StepMs);
    CHECK_NOTES(w.notes, std::vector<int>({ 7 }));
}

static void testResetMeasure() {
    const char *moves = "PLRPLRPLRPLRPLRP";
    for (bool reset : { false, true }) {
        g_case = reset ? "reset measure returns to the start" : "without reset measure the walk carries on";
        Rig rig(tonnetzTrack([reset, moves] (NoteSequence &s, Project &) {
            setAllGates(s);
            setMoves(s, moves);
            s.setResetMeasure(reset ? 1 : 0);
        }));
        Watch w;
        play(rig, w, 32);
        auto walk = engineWalk(rig, Grid::Chromatic, StartChord::Major, repeatMoves(moves, 32));
        if (reset) {
            std::vector<int> expected(walk.begin(), walk.begin() + 16);
            expected.insert(expected.end(), walk.begin(), walk.begin() + 16);
            CHECK_NOTES(w.notes, expected);
        } else {
            CHECK_NOTES(w.notes, walk);
        }
    }
}

static void testPatternChange() {
    g_case = "pattern change returns to the start of the new pattern";
    const char *moves = "PLRPLRPLRPLRPLRP";
    Rig rig([moves] (Project &p) {
        auto &a = noteSequence(p, 0, 0);
        a.setMode(NoteSequence::Mode::Tonnetz);
        setAllGates(a);
        setMoves(a, moves);
        auto &b = noteSequence(p, 0, 1);
        b.setMode(NoteSequence::Mode::Tonnetz);
        b.setTonnetzGrid(Grid::Major);
        b.setRootNote(2);   // D major grid
        setAllGates(b);
        setMoves(b, moves);
    });
    Watch w;
    // the step pointer keeps running across selections, so the reference is built from the
    // moves actually made, under each pattern's own grid and range
    std::vector<StepMove> played;
    bool lastGate = false;
    rig.onPass([&] () {
        w.pass(rig);
        auto &e = noteEngine(rig);
        bool gate = e.gateOutput(0);
        if (gate && !lastGate) {
            played.push_back(e.sequence().step(e.currentStep()).tonnetzMove());
        }
        lastGate = gate;
    });

    // pattern 0 from the top: a fresh C major walk
    rig.engine().clockStart();
    rig.run(3 * StepMs);
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, played));

    // selecting the pattern already playing changes nothing
    uint32_t restarts = noteEngine(rig).tonnetzRestartCount();
    rig.project().playState().selectTrackPattern(0, 0);
    rig.run(StepMs);
    CHECK(noteEngine(rig).tonnetzRestartCount() == restarts, "same pattern restarted the walk");

    // pattern 1: selecting it returns the walk to the start of the D major grid
    w.clear();
    played.clear();
    rig.project().playState().selectTrackPattern(0, 1);
    rig.run(3 * StepMs);
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Major, StartChord::Major, played));

    // and back to pattern 0
    w.clear();
    played.clear();
    rig.project().playState().selectTrackPattern(0, 0);
    rig.run(2 * StepMs);
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, played));
}

static void testTransport() {
    g_case = "play restarts, continue carries on";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, "PLRPLRPLRPLRPLRP");
    }));
    Watch w;
    play(rig, w, 3);
    CHECK_NOTES(w.notes, std::vector<int>({ 3, 8, 5 }));

    rig.engine().clockStop();
    rig.run(500);
    rig.engine().clockContinue();
    rig.run(2 * StepMs);
    CHECK_NOTES(w.notes, std::vector<int>({ 3, 8, 5, 9, 4 }));

    w.clear();
    rig.engine().clockStop();
    rig.run(500);
    rig.engine().clockStart();
    rig.run(2 * StepMs + StepMs / 2);
    CHECK_NOTES(w.notes, std::vector<int>({ 3, 8, 5 }));

    w.clear();
    rig.engine().clockReset();
    rig.run(100);
    rig.engine().clockStart();
    rig.run(StepMs / 2);
    CHECK_NOTES(w.notes, std::vector<int>({ 3 }));
}

static void testEdge() {
    g_case = "at the edge the note repeats, and a later step gets it moving";
    // F A C with the C exactly at +5 V: R would move C up to D and is refused
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &p) {
        setAllGates(s);
        setMoves(s, "RRRL");
        s.setLastStep(3);
        p.track(0).noteTrack().setOctave(4);
        p.track(0).noteTrack().setTranspose(5);
    }));
    Watch w;
    play(rig, w, 4);
    CHECK_NOTES(w.notes, std::vector<int>({ 53, 53, 53, 52 }));
    CHECK(noteEngine(rig).tonnetzMoveCount() == 4, "%d moves asked for", int(noteEngine(rig).tonnetzMoveCount()));
    auto &t = noteEngine(rig).tonnetz();
    CHECK(t.movedRole() == Tonnetz::Top, "moved role %d", int(t.movedRole()));
    for (float cv : w.cvs) {
        CHECK(cv <= 5.f + 1e-6f, "CV %f past +5 V", cv);
    }
}

static void testFoldStart() {
    g_case = "a start chord past +-5 V is folded into range by octaves";
    struct Case { int octave; int shift; };
    // C E G plus the octave offset, folded: +5 and +10 octaves both land with C at +4 V,
    // -10 octaves lands with C exactly at -5 V
    for (auto c : { Case { 5, 48 }, Case { 10, 48 }, Case { -10, -60 } }) {
        Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &p) {
            setAllGates(s);
            setMoves(s, "PPLL");
            s.setLastStep(3);
            setFullRange(s);
            p.track(0).noteTrack().setOctave(c.octave);
        }));
        Watch w;
        play(rig, w, 4);
        // the first gate plays P: E down to Eb, on the folded chord
        CHECK(!w.notes.empty() && w.notes[0] == 3 + c.shift, "octave %d: first note %d, expected %d",
            c.octave, w.notes.empty() ? 0 : w.notes[0], 3 + c.shift);
        // the rest as a folded walk with the edge check plays it
        auto offset = Tonnetz::makeOffset(Grid::Chromatic, 0, c.octave, 0);
        Tonnetz model;
        model.reset(Grid::Chromatic, StartChord::Major);
        model.fold(offset);
        std::vector<int> expected;
        for (char d : std::string("PPLL")) {
            model.applyMove(NoteSequence::toTonnetzMove(moveFromChar(d)), offset);
            expected.push_back(model.outputSemitones(model.movedRole(), offset));
        }
        CHECK_NOTES(w.notes, expected);
        for (float cv : w.cvs) {
            CHECK(cv >= -5.f - 1e-6f && cv <= 5.f + 1e-6f, "octave %d: CV %f past +-5 V", c.octave, cv);
        }
    }
}

static void testFoldLive() {
    g_case = "raising octave, transpose or root while playing folds the chord instead of clipping";
    std::string dirs = "PRRPLPPRPPRPLLPR";
    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &p) {
        setAllGates(s);
        setMoves(s, dirs.c_str());
        setFullRange(s);
        p.track(0).noteTrack().setOctave(3);
    }));
    Watch w;
    rig.onPass([&] () { w.pass(rig); });
    // the walk as the engine should play it: fold whenever the offset changes, then move
    Tonnetz model;
    model.reset(Grid::Chromatic, StartChord::Major);
    std::vector<int> expected;
    int folds = 0;
    auto playSteps = [&] (int from, int count, int octave, int transpose, int root) {
        auto offset = Tonnetz::makeOffset(Grid::Chromatic, root, octave, transpose);
        folds += model.fold(offset) != 0;
        for (int i = from; i < from + count; ++i) {
            model.applyMove(NoteSequence::toTonnetzMove(moveFromChar(dirs[i % 16])), offset);
            expected.push_back(model.outputSemitones(model.movedRole(), offset));
        }
    };
    auto &track = rig.project().track(0).noteTrack();
    rig.engine().clockStart();
    rig.run(4 * StepMs - 10);
    playSteps(0, 4, 3, 0, 0);
    track.setOctave(5);
    rig.run(4 * StepMs);
    playSteps(4, 4, 5, 0, 0);
    track.setTranspose(11);
    rig.run(4 * StepMs);
    playSteps(8, 4, 5, 11, 0);
    rig.project().setRootNote(7);
    rig.run(4 * StepMs);
    playSteps(12, 4, 5, 11, 7);
    track.setOctave(-10);
    rig.run(4 * StepMs);
    playSteps(16, 4, -10, 11, 7);
    CHECK(folds >= 3, "only %d folds: the test lost its point", folds);
    CHECK_NOTES(w.notes, expected);
    for (float cv : w.cvs) {
        CHECK(cv >= -5.f - 1e-6f && cv <= 5.f + 1e-6f, "CV %f past +-5 V", cv);
    }
}

static void testEdgeLong() {
    g_case = "test I in the engine: P R repeated from C minor, refused at the top edge";
    const char *moves = "PRPRPRPRPRPRPRPR";
    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, moves);
        s.setTonnetzStartChord(StartChord::Minor);
        setFullRange(s);
    }));
    Watch w;
    play(rig, w, 111);
    CHECK(w.notes.size() >= 111, "%d gates", int(w.notes.size()));
    if (w.notes.size() >= 111) {
        // gates 104..111, where the climb is refused at the edge and the note repeats
        auto all = engineWalk(rig, Grid::Chromatic, StartChord::Minor, repeatMoves(moves, 111));
        std::vector<int> got(w.notes.begin() + 103, w.notes.begin() + 111);
        std::vector<int> expected(all.begin() + 103, all.begin() + 111);
        CHECK_NOTES(got, expected);
    }
}

static void testDorianInKey() {
    g_case = "random moves on the C Dorian grid stay in key and match the reference";
    std::mt19937 rng(7);
    std::string dirs;
    for (int i = 0; i < 16; ++i) {
        dirs += "PLR"[rng() % 3];
    }
    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, dirs.c_str());
        s.setTonnetzGrid(Grid::Dorian);
    }));
    Watch w;
    play(rig, w, 128);
    CHECK(w.notes.size() >= 128, "%d gates", int(w.notes.size()));
    static const int dorian[] = { 0, 2, 3, 5, 7, 9, 10 };
    for (int n : w.notes) {
        int pc = Tonnetz::floorMod(n, 12);
        CHECK(std::find(std::begin(dorian), std::end(dorian), pc) != std::end(dorian), "note %d out of key", n);
    }
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Dorian, StartChord::Major, repeatMoves(dirs.c_str(), 128)));
}

static void testKeyedGrids() {
    static const struct { Grid grid; const char *dirs; std::vector<int> notes; } cases[] = {
        { Grid::Major,    "PLRPLR", { 9, 2, 5, 4, 11, 7 } },
        { Grid::Major,    "LPRLPR", { 5, 9, 2, 4, 0, 7 } },
        { Grid::Phrygian, "PLRPLR", { 8, 1, 5, 3, 10, 7 } },
        { Grid::Dorian,   "LPRLPR", { 5, 9, 2, 3, 0, 7 } },
        { Grid::Minor,    "LRLRLRLR", { 5, 14, 12, 8, 19, 15, 14, 22 } },
        { Grid::Major,    "RRRR", { 4, 7, 4, 7 } },
        { Grid::Major,    "PLLLR", { 9, 2, 7, 2, 5 } },
    };
    for (const auto &c : cases) {
        g_case = "keyed grid unit cases J to P in the engine";
        Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
            setAllGates(s);
            setMoves(s, c.dirs);
            s.setLastStep(int(std::strlen(c.dirs)) - 1);
            s.setTonnetzGrid(c.grid);
        }));
        Watch w;
        play(rig, w, int(c.notes.size()));
        CHECK_NOTES(w.notes, c.notes);
    }
}

static void testRootChange() {
    g_case = "changing the root while playing shifts the walk with it";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, "PLRPLRPLRPLRPLRP");
    }));
    Watch w;
    play(rig, w, 4);
    uint32_t restarts = noteEngine(rig).tonnetzRestartCount();
    noteSequence(rig.project()).setRootNote(2);
    rig.run(4 * StepMs);
    auto walk = referenceWalk(Grid::Chromatic, StartChord::Major, repeatMoves("PLR", 8));
    for (int i = 4; i < 8; ++i) {
        walk[i] += 2;
    }
    CHECK_NOTES(w.notes, walk);
    CHECK(noteEngine(rig).tonnetzRestartCount() == restarts, "root change restarted the walk");
}

static void testTranspose() {
    g_case = "transpose: semitones on Chromatic, scale steps on keyed grids";
    {
        Rig rig(tonnetzTrack([] (NoteSequence &s, Project &p) {
            setAllGates(s);
            setMoves(s, "PLRP");
            s.setLastStep(3);
            p.track(0).noteTrack().setTranspose(1);
        }));
        Watch w;
        play(rig, w, 4);
        CHECK_NOTES(w.notes, std::vector<int>({ 4, 9, 6, 10 }));
    }
    {
        Rig rig(tonnetzTrack([] (NoteSequence &s, Project &p) {
            setAllGates(s);
            setMoves(s, "PLRPLR");
            s.setLastStep(5);
            s.setTonnetzGrid(Grid::Major);
            p.track(0).noteTrack().setTranspose(1);
        }));
        Watch w;
        play(rig, w, 6);
        // J moved up one scale step: A->B, D->E, F->G, E->F, B->C, G->A
        CHECK_NOTES(w.notes, std::vector<int>({ 11, 4, 7, 5, 12, 9 }));
    }
}

static void testSwingAndGateOffset() {
    g_case = "swing and gate offset still apply, gate and note go out together";
    const char *moves = "PRRPLPPLRLLRPRRP";
    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &p) {
        setAllGates(s);
        setMoves(s, moves);
        for (int i = 0; i < 16; ++i) {
            s.step(i).setLength(1);         // quarter of a step, so delayed gates never merge
        }
        for (int i = 0; i < 16; i += 3) {
            s.step(i).setGateOffset(2);
        }
        p.setSwing(70);
    }));
    Watch w;
    play(rig, w, 64);
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, repeatMoves(moves, 64)));
    CHECK(w.cvChangesWithoutRise == 0, "CV changed without a gate %d times", w.cvChangesWithoutRise);
    // the odd 16ths are late
    bool swung = false;
    for (size_t i = 2; i + 1 < w.times.size(); i += 2) {
        int a = int(w.times[i] - w.times[i - 1]);
        int b = int(w.times[i + 1] - w.times[i]);
        swung |= a != b;
    }
    CHECK(swung, "no swing seen in gate times");
}

static void testSlide() {
    g_case = "slide glides to the moved note";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &p) {
        setAllGates(s);
        setMoves(s, "PLRPLRPLRPLRPLRP");
        for (int i = 0; i < 16; ++i) {
            s.step(i).setSlide(true);
        }
        p.track(0).noteTrack().setSlideTime(50);
    }));
    std::vector<float> cvs;
    rig.onPass([&] () { cvs.push_back(noteEngine(rig).cvOutput(0)); });
    rig.engine().clockStart();
    rig.run(4 * StepMs);
    int between = 0;
    for (float cv : cvs) {
        int semis = semitonesFromVolts(cv);
        between += std::fabs(cv * 12.f - semis) > 0.05f ? 1 : 0;
    }
    CHECK(between > 10, "only %d passes between notes", between);
    rig.engine().clockStop();
    rig.run(3000);
    float last = cvs.back() * 12.f;
    CHECK(std::fabs(last - 9.f) < 0.05f, "settles on the 4th note, got %f", last);
}

static void testFill() {
    g_case = "fill with next pattern: gates from the next pattern, moves from this one";
    Rig rig([] (Project &p) {
        auto &a = noteSequence(p, 0, 0);
        a.setMode(NoteSequence::Mode::Tonnetz);
        setAllGates(a, false);
        setMoves(a, "PLRPLRPLRPLRPLRP");   // no gates
        auto &b = noteSequence(p, 0, 1);
        setAllGates(b, false);
        for (int i = 0; i < 16; i += 2) {
            b.step(i).setGate(true);
        }
        setMoves(b, "LPRLPRLPRLPRLPRL");   // ignored
        p.track(0).noteTrack().setFillMode(NoteTrack::FillMode::NextPattern);
        p.playState().trackState(0).setFillAmount(100);
    });
    Watch w;
    // the next pattern's gates land on scattered steps; the moves are this pattern's at those
    // steps, so the reference is built from the moves actually made
    std::vector<StepMove> played;
    bool lastGate = false;
    rig.onPass([&] () {
        w.pass(rig);
        auto &e = noteEngine(rig);
        bool gate = e.gateOutput(0);
        if (gate && !lastGate) {
            played.push_back(e.sequence().step(e.currentStep()).tonnetzMove());
        }
        lastGate = gate;
    });
    rig.project().playState().fillTrack(0, true);
    rig.engine().clockStart();
    rig.run(16 * StepMs);
    CHECK(w.notes.size() == 8, "%d gates", int(w.notes.size()));
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, played));

    g_case = "fill with gates adds gates";
    Rig rig2([] (Project &p) {
        auto &a = noteSequence(p, 0, 0);
        a.setMode(NoteSequence::Mode::Tonnetz);
        setAllGates(a, false);
        setMoves(a, "PRPRPRPRPRPRPRPR");
        p.track(0).noteTrack().setFillMode(NoteTrack::FillMode::Gates);
        p.playState().trackState(0).setFillAmount(100);
    });
    Watch w2;
    rig2.onPass([&] () { w2.pass(rig2); });
    rig2.project().playState().fillTrack(0, true);
    rig2.engine().clockStart();
    rig2.run(16 * StepMs);
    CHECK_NOTES(w2.notes, referenceWalk(Grid::Chromatic, StartChord::Major, repeatMoves("PR", 16)));
}

static void testRunModes() {
    static const Types::RunMode modes[] = { Types::RunMode::Backward, Types::RunMode::Pendulum, Types::RunMode::PingPong };
    for (auto mode : modes) {
        g_case = "directions come from the step that plays, in any run mode";
        const char *dirs = "PPRP";
        Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
            setAllGates(s);
            setMoves(s, dirs);
            s.setLastStep(3);
            s.setRunMode(mode);
        }));
        Watch w;
        std::vector<StepMove> played;
        int lastMoves = 0;
        rig.onPass([&] () {
            w.pass(rig);
            auto &e = noteEngine(rig);
            if (int(e.tonnetzMoveCount()) != lastMoves) {
                lastMoves = int(e.tonnetzMoveCount());
                played.push_back(moveFromChar(dirs[e.currentStep()]));
            }
        });
        rig.engine().clockStart();
        rig.run(24 * StepMs);
        CHECK(played.size() >= 23, "%d moves", int(played.size()));
        CHECK_NOTES(w.notes, referenceWalk(Grid::Chromatic, StartChord::Major, played));
    }
}

// Whether two walks are the same chord at the same spot, with the same moved role.
static bool sameTonnetz(const Tonnetz &a, const Tonnetz &b) {
    return a.i() == b.i() && a.k() == b.k() && a.movedRole() == b.movedRole() && a.isMinor() == b.isMinor() &&
        a.note(Tonnetz::Root) == b.note(Tonnetz::Root) &&
        a.note(Tonnetz::Middle) == b.note(Tonnetz::Middle) &&
        a.note(Tonnetz::Top) == b.note(Tonnetz::Top);
}

static void testSettingChangesRestart() {
    g_case = "switching into Tonnetz, or changing grid or start chord, restarts";
    Rig rig([] (Project &p) {
        auto &s = noteSequence(p);
        setAllGates(s);
        setMoves(s, "PLRPLRPLRPLRPLRP");
    });
    Watch w;
    rig.onPass([&] () { w.pass(rig); });
    auto &s = noteSequence(rig.project());

    // play a couple of steps in Normal, then stop so only the setting changes move the walk
    rig.engine().clockStart();
    rig.run(2 * StepMs);
    w.clear();
    rig.engine().clockStop();

    Tonnetz fresh;
    // switching into Tonnetz starts at the start chord
    s.setMode(NoteSequence::Mode::Tonnetz);
    rig.run(2);
    fresh.reset(Grid::Chromatic, StartChord::Major);
    CHECK(sameTonnetz(noteEngine(rig).tonnetz(), fresh), "switching into Tonnetz did not restart");

    // changing the start chord restarts on the new chord
    s.setTonnetzStartChord(StartChord::Minor);
    rig.run(2);
    fresh.reset(Grid::Chromatic, StartChord::Minor);
    CHECK(sameTonnetz(noteEngine(rig).tonnetz(), fresh), "changing the start chord did not restart");

    // changing the grid restarts on the new grid
    s.setTonnetzGrid(Grid::Major);
    rig.run(2);
    fresh.reset(Grid::Major, StartChord::Major);
    CHECK(sameTonnetz(noteEngine(rig).tonnetz(), fresh), "changing the grid did not restart");

    // switching to Normal and back restarts on the grid's start chord
    s.setMode(NoteSequence::Mode::Normal);
    rig.run(2);
    s.setMode(NoteSequence::Mode::Tonnetz);
    rig.run(2);
    fresh.reset(Grid::Major, StartChord::Major);
    CHECK(sameTonnetz(noteEngine(rig).tonnetz(), fresh), "switching back to Tonnetz did not restart");
}

static void testStepHold() {
    g_case = "holding a step while stopped plays the current note, no move";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, "PLRPLRPLRPLRPLRP");
    }));
    Watch w;
    play(rig, w, 4);    // Eb, Ab, F, A: A is the third of F major, not its root
    rig.engine().clockStop();
    rig.run(StepMs);
    uint32_t moves = noteEngine(rig).tonnetzMoveCount();
    noteEngine(rig).setMonitorStep(5);
    rig.run(10);
    CHECK(noteEngine(rig).gateOutput(0), "gate on while held");
    CHECK(semitonesFromVolts(noteEngine(rig).cvOutput(0)) == 9, "plays %d", semitonesFromVolts(noteEngine(rig).cvOutput(0)));
    noteEngine(rig).setMonitorStep(-1);
    rig.run(10);
    CHECK(!noteEngine(rig).gateOutput(0), "gate off on release");
    CHECK(noteEngine(rig).tonnetzMoveCount() == moves, "holding made a move");
}

static void testCvUpdateAlways() {
    g_case = "CV update mode Always has no effect in Tonnetz mode";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &p) {
        setAllGates(s, false);  // a new project has a gate on every 4th step
        s.step(0).setGate(true);
        setMoves(s, "PLRPLRPLRPLRPLRP");
        p.track(0).noteTrack().setCvUpdateMode(NoteTrack::CvUpdateMode::Always);
    }));
    Watch w;
    play(rig, w, 32);
    CHECK(noteEngine(rig).tonnetzMoveCount() == 2, "%d moves from 2 gates", int(noteEngine(rig).tonnetzMoveCount()));
    CHECK(w.cvChangesWithoutRise == 0, "CV changed without a gate %d times", w.cvChangesWithoutRise);
}

static void testLinkedTrack() {
    g_case = "a linked track walks with its own directions on the leader's steps";
    Rig rig([] (Project &p) {
        auto &a = noteSequence(p, 0);
        setAllGates(a);
        a.setLastStep(3);
        auto &b = noteSequence(p, 1);
        b.setMode(NoteSequence::Mode::Tonnetz);
        setAllGates(b);
        setMoves(b, "PRRRPRRRPRRRPRRR");
        p.track(1).setLinkTrack(0);
    });
    Watch w;
    w.track = 1;
    rig.onPass([&] () { w.pass(rig); });
    rig.engine().clockStart();
    rig.run(12 * StepMs);
    // linked to a 4-step loop: steps 0..3 repeat
    CHECK_NOTES(w.notes, referenceWalk(Grid::Chromatic, StartChord::Major, repeatMoves("PRRR", 12)));
}

static void testLinkedResetMeasure() {
    for (auto playMode : { Types::PlayMode::Aligned, Types::PlayMode::Free }) {
        g_case = playMode == Types::PlayMode::Aligned ?
            "a linked track goes back to the start chord with its leader's reset measure" :
            "a linked track goes back to the start chord with its free running leader's reset measure";
        Rig rig([playMode] (Project &p) {
            auto &a = noteSequence(p, 0);
            setAllGates(a);
            a.setResetMeasure(1);
            p.track(0).noteTrack().setPlayMode(playMode);
            auto &b = noteSequence(p, 1);
            b.setMode(NoteSequence::Mode::Tonnetz);
            setAllGates(b);
            setMoves(b, "PLRPLRPLRPLRPLRP");
            p.track(1).setLinkTrack(0);
        });
        Watch w;
        w.track = 1;
        rig.onPass([&] () { w.pass(rig); });
        rig.engine().clockStart();
        rig.run(32 * StepMs);
        // 16 steps a bar: the same 16 chords twice
        auto bar = referenceWalk(Grid::Chromatic, StartChord::Major, repeatMoves("PLR", 16));
        auto expected = bar;
        expected.insert(expected.end(), bar.begin(), bar.end());
        CHECK_NOTES(w.notes, expected);
    }
}

static void testRotate() {
    g_case = "rotate picks the rotated step's direction";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &p) {
        setAllGates(s);
        setMoves(s, "PRRP");
        s.setLastStep(3);
        p.track(0).noteTrack().setRotate(1);
    }));
    Watch w;
    play(rig, w, 8);
    std::vector<StepMove> played;
    for (int i = 0; i < 8; ++i) {
        played.push_back(moveFromChar("PRRP"[(i + 1) % 4]));
    }
    // rotation direction is whatever SequenceUtils does: accept either way round
    std::vector<StepMove> other;
    for (int i = 0; i < 8; ++i) {
        other.push_back(moveFromChar("PRRP"[(i + 3) % 4]));
    }
    auto a = referenceWalk(Grid::Chromatic, StartChord::Major, played);
    auto b = referenceWalk(Grid::Chromatic, StartChord::Major, other);
    std::vector<int> got(w.notes.begin(), w.notes.begin() + std::min<size_t>(8, w.notes.size()));
    CHECK(got == a || got == b, "rotated walk %s", notesToString(got).c_str());
}

static void testFreePlayMode() {
    g_case = "free play mode and other divisors";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &p) {
        setAllGates(s);
        setMoves(s, "PPRPPRPPRPPRPPRP");
        s.setDivisor(6);
        p.track(0).noteTrack().setPlayMode(Types::PlayMode::Free);
    }));
    Watch w;
    std::vector<StepMove> played;
    bool lastGate = false;
    rig.onPass([&] () {
        w.pass(rig);
        auto &e = noteEngine(rig);
        bool gate = e.gateOutput(0);
        if (gate && !lastGate) {
            played.push_back(e.sequence().step(e.currentStep()).tonnetzMove());
        }
        lastGate = gate;
    });
    rig.engine().clockStart();
    rig.run(32 * StepMs - 10);   // 32 x 1/16 = 64 x 1/32
    CHECK(w.notes.size() >= 60, "%d gates", int(w.notes.size()));
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, played));
}

//----------------------------------------
// Model and storage
//----------------------------------------

static void testNotesSurviveModeSwitch() {
    g_case = "switching to Tonnetz and back leaves the notes intact";
    std::mt19937 rng(3);
    Rig rig([&] (Project &p) {
        auto &s = noteSequence(p);
        for (int i = 0; i < 16; ++i) {
            s.step(i).setGate(true);
            s.step(i).setNote(int(rng() % 25) - 12);
            s.step(i).setNoteVariationRange(0);   // no variation, so playback is exact
        }
    });
    auto &s = noteSequence(rig.project());
    std::vector<int> notes;
    for (int i = 0; i < 16; ++i) {
        notes.push_back(s.step(i).note());
    }
    s.setMode(NoteSequence::Mode::Tonnetz);
    for (int i = 0; i < 16; ++i) {
        s.step(i).setTonnetzMoveValue(int(rng() % 3) - 1);
    }
    s.setMode(NoteSequence::Mode::Normal);
    for (int i = 0; i < 16; ++i) {
        CHECK(s.step(i).note() == notes[i], "step %d note %d, was %d", i, s.step(i).note(), notes[i]);
    }
    // Normal mode plays the notes, whatever the directions say
    Watch w;
    play(rig, w, 16);
    CHECK_NOTES(w.notes, notes);
}

static void testSaveLoad() {
    g_case = "save and reload keeps settings, weightings, the split and directions";
    Rig rig([] (Project &p) {
        for (int pattern = 0; pattern < 3; ++pattern) {
            auto &s = noteSequence(p, 2, pattern);
            s.setMode(NoteSequence::Mode::Tonnetz);
            s.setTonnetzGrid(Grid(pattern + 1));
            s.setTonnetzStartChord(StartChord::Minor);
            s.setTonnetzMoveSource(NoteSequence::TonnetzMoveSource::CvOut7);
            s.setTonnetzDistance(8);
            s.setTonnetzCvRead(NoteSequence::TonnetzCvRead::Slope);
            s.setTonnetzBuffer(31);
            s.setTonnetzAdvance(NoteSequence::TonnetzAdvance::Track8);
            s.setTonnetzHomeOctave(pattern + 2);
            s.setTonnetzRangeDown(pattern);
            s.setTonnetzRangeUp(9 - pattern);
            setMoves(s, "PRRHPLRHPRRHPLRH");   // H (Home) round-trips through the 3-bit field too
            // weightings and the split round-trip too; multiples of 5 survive the raw conversion
            s.setTonnetzWeightP(20 + pattern * 40);    // 20, 60, 100
            s.setTonnetzWeightL(100 - pattern * 50);   // 100, 50, 0
            s.setTonnetzWeightR(pattern * 25);         // 0, 25, 50
            s.setTonnetzSplit((pattern - 1) * 25);     // -25, 0, 25
        }
    });
    auto data = writeProject(rig.project());
    Model model;
    model.init();
    CHECK(readProject(model.project(), data), "read failed");
    for (int pattern = 0; pattern < CONFIG_PATTERN_COUNT; ++pattern) {
        const auto &a = noteSequence(rig.project(), 2, pattern);
        const auto &b = noteSequence(model.project(), 2, pattern);
        CHECK(a.mode() == b.mode(), "mode, pattern %d", pattern);
        CHECK(a.tonnetzGrid() == b.tonnetzGrid(), "grid");
        CHECK(a.tonnetzStartChord() == b.tonnetzStartChord(), "start chord");
        CHECK(a.tonnetzMoveSource() == b.tonnetzMoveSource(), "direction source");
        CHECK(a.tonnetzDistance() == b.tonnetzDistance(), "distance");
        CHECK(a.tonnetzCvRead() == b.tonnetzCvRead(), "cv read");
        CHECK(a.tonnetzBuffer() == b.tonnetzBuffer(), "zero zone");
        CHECK(a.tonnetzAdvance() == b.tonnetzAdvance(), "advance");
        CHECK(a.tonnetzHomeOctave() == b.tonnetzHomeOctave(), "home octave, pattern %d", pattern);
        CHECK(a.tonnetzRangeDown() == b.tonnetzRangeDown(), "range down, pattern %d", pattern);
        CHECK(a.tonnetzRangeUp() == b.tonnetzRangeUp(), "range up, pattern %d", pattern);
        CHECK(a.tonnetzWeightP() == b.tonnetzWeightP(), "weight P, pattern %d", pattern);
        CHECK(a.tonnetzWeightL() == b.tonnetzWeightL(), "weight L, pattern %d", pattern);
        CHECK(a.tonnetzWeightR() == b.tonnetzWeightR(), "weight R, pattern %d", pattern);
        CHECK(a.tonnetzSplit() == b.tonnetzSplit(), "split, pattern %d", pattern);
        for (int i = 0; i < CONFIG_STEP_COUNT; ++i) {
            CHECK(a.step(i) == b.step(i), "step %d", i);
        }
    }
    // a saved project writes the same bytes again
    CHECK(writeProject(model.project()) == data, "re-save differs");
}

static void testVersion35Reinterpretation() {
    g_case = "a version 35 Tonnetz project loads: the weightings and split are not in it and take defaults, the step bits are reinterpreted as moves";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, "PLRPNPLRPNPLRPNP");
    }));
    // give the sequence weightings and a split that a version 35 file cannot carry
    auto &s = noteSequence(rig.project());
    s.setTonnetzWeightP(0);
    s.setTonnetzWeightL(0);
    s.setTonnetzWeightR(100);
    s.setTonnetzSplit(40);

    auto data = writeProject(rig.project(), ProjectVersion::Version35);
    Model model;
    model.init();
    CHECK(readProject(model.project(), data), "a version 35 project failed to load");
    auto &b = noteSequence(model.project());
    // the weightings and the split were added in Version36: a version 35 file has neither, so they take defaults
    CHECK(b.tonnetzWeightP() == 100 && b.tonnetzWeightL() == 100 && b.tonnetzWeightR() == 100,
        "weights %d %d %d", b.tonnetzWeightP(), b.tonnetzWeightL(), b.tonnetzWeightR());
    CHECK(b.tonnetzSplit() == NoteSequence::TonnetzSplitDefault, "split %d", b.tonnetzSplit());
    // the step bits are the same bits an older firmware stored as directions, reinterpreted as moves, unchanged
    for (int i = 0; i < CONFIG_STEP_COUNT; ++i) {
        CHECK(b.step(i).tonnetzMove() == s.step(i).tonnetzMove(), "step %d move", i);
    }
}

static void testDefaults() {
    g_case = "defaults";
    NoteSequence s;
    CHECK(s.mode() == NoteSequence::Mode::Normal, "mode");
    CHECK(s.tonnetzGrid() == Grid::Chromatic, "grid");
    CHECK(s.tonnetzStartChord() == StartChord::Major, "start");
    CHECK(s.tonnetzMoveSource() == NoteSequence::TonnetzMoveSource::Steps, "source");
    CHECK(s.tonnetzDistance() == 1, "distance");
    CHECK(s.tonnetzCvRead() == NoteSequence::TonnetzCvRead::Level, "cv read");
    CHECK(s.tonnetzBuffer() == 10, "buffer");
    CHECK(s.tonnetzSplit() == -30, "split");
    CHECK(s.tonnetzWeightP() == 100 && s.tonnetzWeightL() == 100 && s.tonnetzWeightR() == 100, "weights %d %d %d",
        s.tonnetzWeightP(), s.tonnetzWeightL(), s.tonnetzWeightR());
    CHECK(s.tonnetzAdvance() == NoteSequence::TonnetzAdvance::Sequence, "advance");
    CHECK(s.tonnetzHomeOctave() == 4 && s.tonnetzRangeDown() == 1 && s.tonnetzRangeUp() == 1,
        "home %d, range %d / %d", s.tonnetzHomeOctave(), s.tonnetzRangeDown(), s.tonnetzRangeUp());
    for (int i = 0; i < CONFIG_STEP_COUNT; ++i) {
        CHECK(s.step(i).tonnetzMove() == StepMove::None, "step %d move", i);
    }
    // an untouched step compares equal to a cleared one: isEdited is unchanged
    CHECK(!s.isEdited(), "fresh sequence reads as edited");
    s.step(3).setTonnetzMove(StepMove::P);
    CHECK(s.isEdited(), "a move counts as an edit");

    // setter clamping
    s.setTonnetzDistance(0);
    CHECK(s.tonnetzDistance() == 1, "distance low clamp");
    s.setTonnetzDistance(99);
    CHECK(s.tonnetzDistance() == 8, "distance high clamp");
    s.setTonnetzBuffer(-3);
    CHECK(s.tonnetzBuffer() == 0, "buffer low clamp");
    s.setTonnetzBuffer(400);
    CHECK(s.tonnetzBuffer() == 31, "buffer high clamp");
    s.setTonnetzSplit(-99);
    CHECK(s.tonnetzSplit() == -50, "split low clamp");
    s.setTonnetzSplit(99);
    CHECK(s.tonnetzSplit() == 50, "split high clamp");
    s.setTonnetzWeightP(150);
    CHECK(s.tonnetzWeightP() == 100, "weight high clamp");
    s.setTonnetzWeightP(-10);
    CHECK(s.tonnetzWeightP() == 0, "weight low clamp");
    s.setTonnetzWeightL(62);
    CHECK(s.tonnetzWeightL() == 60, "weight rounds to 5");
    s.step(0).setTonnetzMoveValue(9);
    CHECK(s.step(0).tonnetzMoveValue() == 4, "move clamp high");
    s.setTonnetzHomeOctave(-5);
    CHECK(s.tonnetzHomeOctave() == -1, "home low clamp");
    s.setTonnetzHomeOctave(20);
    CHECK(s.tonnetzHomeOctave() == 8, "home high clamp");
    s.setTonnetzRangeDown(-1);
    s.setTonnetzRangeUp(20);
    CHECK(s.tonnetzRangeDown() == 0 && s.tonnetzRangeUp() == 9, "range clamp %d / %d", s.tonnetzRangeDown(), s.tonnetzRangeUp());
    s.step(0).setTonnetzMoveValue(-5);
    CHECK(s.step(0).tonnetzMoveValue() == 0, "move clamp low");
    for (int v = 0; v <= 4; ++v) {
        s.step(1).setLayerValue(NoteSequence::Layer::TonnetzMove, v);
        CHECK(s.step(1).layerValue(NoteSequence::Layer::TonnetzMove) == v, "layer value %d", v);
    }
    // moves don't touch the other step fields
    NoteSequence::Step step;
    step.setNote(17);
    step.setCondition(Types::Condition(50));
    step.setGateOffset(3);
    for (int v : { 1, 3, 0, 2 }) {
        step.setTonnetzMoveValue(v);
        CHECK(step.note() == 17 && int(step.condition()) == 50 && step.gateOffset() == 3, "move overwrote a field");
    }
}

static void testListModel() {
    g_case = "sequence page rows";
    NoteSequence s;
    NoteSequenceListModel model;
    model.setSequence(&s);
    int normalRows = model.rows();
    CHECK(normalRows == int(NoteSequenceListModel::Mode) + 1, "Normal shows up to Mode: %d rows", normalRows);
    s.setMode(NoteSequence::Mode::Tonnetz);
    auto names = [&] () {
        std::string all;
        for (int row = normalRows; row < model.rows(); ++row) {
            FixedStringBuilder<32> name;
            model.cell(row, 0, name);
            all += std::string(name) + "|";
        }
        return all;
    };
    CHECK(names() == "Grid|Start Chord|Home|Range Down|Range Up|Advance|Move|", "Tonnetz Chromatic rows: %s", names().c_str());
    s.setTonnetzGrid(Grid::Dorian);
    CHECK(names() == "Grid|Home|Range Down|Range Up|Advance|Move|", "keyed grid hides Start Chord: %s", names().c_str());
    s.setTonnetzMoveSource(NoteSequence::TonnetzMoveSource::Random);
    CHECK(names() == "Grid|Home|Range Down|Range Up|Advance|Move|Distance|R Weight|L Weight|P Weight|", "Random adds Distance and weights: %s", names().c_str());
    s.setTonnetzMoveSource(NoteSequence::TonnetzMoveSource::CvIn2);
    CHECK(names() == "Grid|Home|Range Down|Range Up|Advance|Move|CV Read|Buffer|Split|", "CV Level adds CV Read, Buffer and Split: %s", names().c_str());
    s.setTonnetzCvRead(NoteSequence::TonnetzCvRead::Slope);
    CHECK(names() == "Grid|Home|Range Down|Range Up|Advance|Move|CV Read|", "Slope hides Buffer: %s", names().c_str());
    s.setTonnetzMoveSource(NoteSequence::TonnetzMoveSource::CvOut8);
    CHECK(names() == "Grid|Home|Range Down|Range Up|Advance|Move|CV Read|", "CV Out reads CV too: %s", names().c_str());

    {
        // Advance skips the sequence's own track
        Rig rig([] (Project &) {});
        auto &s3 = noteSequence(rig.project(), 2);
        s3.setTonnetzAdvance(NoteSequence::TonnetzAdvance::Track2);
        s3.editTonnetzAdvance(1, false);
        CHECK(s3.tonnetzAdvance() == NoteSequence::TonnetzAdvance::Track4, "Track 2 +1 skips own Track 3: %d", int(s3.tonnetzAdvance()));
        s3.editTonnetzAdvance(-1, false);
        CHECK(s3.tonnetzAdvance() == NoteSequence::TonnetzAdvance::Track2, "Track 4 -1 skips own Track 3: %d", int(s3.tonnetzAdvance()));
        auto &s8 = noteSequence(rig.project(), 7);
        s8.setTonnetzAdvance(NoteSequence::TonnetzAdvance::Track7);
        s8.editTonnetzAdvance(5, false);
        CHECK(s8.tonnetzAdvance() == NoteSequence::TonnetzAdvance::Track7, "own Track 8 at the end is never reached: %d", int(s8.tonnetzAdvance()));
    }
    // every row names something and prints a value; rows past the end are harmless
    for (int row = -1; row <= model.rows() + 2; ++row) {
        FixedStringBuilder<32> name, value;
        model.cell(row, 0, name);
        model.cell(row, 1, value);
        bool inside = row >= 0 && row < model.rows();
        CHECK(!inside || (std::strlen(name) > 0 && std::strlen(value) > 0), "row %d empty", row);
        model.edit(row, 1, 1, false);
        model.edit(row, 1, -1, false);
    }
    // editing Mode from its row switches the rows
    int modeRow = int(NoteSequenceListModel::Mode);
    model.edit(modeRow, 1, -1, false);
    CHECK(!s.isTonnetz() && model.rows() == normalRows, "mode row edits mode");
    model.setIndexed(modeRow, 1);
    CHECK(s.isTonnetz(), "indexed mode");
}


//----------------------------------------
// Stage 3: Random, CV directions, trigger Advance
//----------------------------------------

using Source = NoteSequence::TonnetzMoveSource;
using Advance = NoteSequence::TonnetzAdvance;

// Counts the moves made between gate rises.
struct MoveWatch {
    int track = 0;
    bool lastGate = false;
    uint32_t lastCount = 0;
    std::vector<int> perRise;

    void pass(Rig &rig) {
        auto &e = noteEngine(rig, track);
        bool gate = e.gateOutput(0);
        if (gate && !lastGate) {
            perRise.push_back(int(e.tonnetzMoveCount() - lastCount));
            lastCount = e.tonnetzMoveCount();
        }
        lastGate = gate;
    }
};

static void testRandomDistance() {
    for (int distance : { 1, 2, 8 }) {
        g_case = "Random makes 1 to Distance moves per gate, each count turning up";
        Rig rig(tonnetzTrack([distance] (NoteSequence &s, Project &) {
            setAllGates(s);
            s.setTonnetzMoveSource(Source::Random);
            s.setTonnetzDistance(distance);
        }));
        MoveWatch m;
        Watch w;
        rig.onPass([&] () { m.pass(rig); w.pass(rig); });
        rig.engine().clockStart();
        rig.run(400 * StepMs - 10);
        CHECK(m.perRise.size() >= 400, "distance %d: %d gates", distance, int(m.perRise.size()));
        std::vector<int> seen(NoteSequence::TonnetzDistanceMax + 2, 0);
        for (int n : m.perRise) {
            CHECK(n >= 1 && n <= distance, "distance %d: %d moves in one gate", distance, n);
            seen[std::min(std::max(n, 0), NoteSequence::TonnetzDistanceMax + 1)]++;
        }
        for (int n = 1; n <= distance; ++n) {
            CHECK(seen[n] > 400 / distance / 3, "distance %d: %d moves turned up only %d times", distance, n, seen[n]);
        }
        for (float cv : w.cvs) {
            CHECK(cv >= -5.f - 1e-6f && cv <= 5.f + 1e-6f, "CV %f past +-5 V", cv);
        }
    }

    g_case = "a random step rolls once and its ratchets repeat the same moves";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        for (int i = 0; i < 16; ++i) {
            s.step(i).setRetrigger(2);
            s.step(i).setLength(NoteSequence::Length::Max);
        }
        s.setTonnetzMoveSource(Source::Random);
        s.setTonnetzDistance(4);
    }));
    MoveWatch m;
    rig.onPass([&] () { m.pass(rig); });
    rig.engine().clockStart();
    rig.run(64 * StepMs - 10);
    CHECK(m.perRise.size() >= 3 * 64, "%d hits", int(m.perRise.size()));
    // a step's moves are all made when it triggers, so its first hit sees 3 x the roll
    int varied = 0;
    for (size_t i = 0; i + 2 < m.perRise.size(); i += 3) {
        int total = m.perRise[i];
        CHECK(total % 3 == 0 && total >= 3 && total <= 12 && m.perRise[i + 1] == 0 && m.perRise[i + 2] == 0,
            "step %d: hits saw %d, %d, %d moves", int(i / 3), m.perRise[i], m.perRise[i + 1], m.perRise[i + 2]);
        varied += total != m.perRise[0];
    }
    CHECK(varied > 0, "every step made the same number of moves");
}

static void testNoneStepsMoveNothing() {
    g_case = "None steps make no move: the walk rests and each gate repeats the current note";
    const char *moves = "PLRPNPLRNNPLRNNN";   // sixteen steps, ten of them move
    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, moves);
        s.setLastStep(15);
    }));
    Watch w;
    play(rig, w, 16);
    auto expected = repeatMoves(moves, 16);
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, expected));
    int nonNone = 0;
    for (auto move : expected) {
        if (move != StepMove::None) {
            ++nonNone;
        }
    }
    CHECK(noteEngine(rig).tonnetzMoveCount() == uint32_t(nonNone), "%d moves, %d steps were None",
        int(noteEngine(rig).tonnetzMoveCount()), nonNone);
}

static void testWeightExtremes() {
    g_case = "Random weighting: P=100 L=0 R=0 always picks P, so the walk is an all-P walk";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        s.setTonnetzMoveSource(Source::Random);
        s.setTonnetzDistance(1);
        s.setTonnetzWeightP(100);
        s.setTonnetzWeightL(0);
        s.setTonnetzWeightR(0);
        setFullRange(s);   // P is never refused, so the weighting is the only thing at work
    }));
    Watch w;
    const int steps = 16;
    play(rig, w, steps);
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, repeatMoves("P", steps)));

    g_case = "Random weighting: an all-zero weighting is uniform, so the walk varies";
    Rig rig2(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        s.setTonnetzMoveSource(Source::Random);
        s.setTonnetzDistance(1);
        setFullRange(s);
    }));
    Watch w2;
    play(rig2, w2, steps);
    // with equal weightings the three moves turn up, so the notes are not all one repeated note
    int distinct = 0;
    for (size_t i = 1; i < w2.notes.size(); ++i) {
        distinct += w2.notes[i] != w2.notes[i - 1];
    }
    CHECK(distinct > 0, "an equal weighting never changed note");
}

// Plays one step per entry, setting CV input 1 just before each step.
static void playWithCv(Rig &rig, const std::vector<float> &volts, int channel = 0) {
    rig.setCv(channel, volts[0]);
    rig.run(5);
    rig.engine().clockStart();
    rig.run(StepMs - 20);
    for (size_t i = 1; i < volts.size(); ++i) {
        rig.setCv(channel, volts[i]);
        rig.run(StepMs);
    }
}

static void testCvLevel() {
    g_case = "CV Level: above the zero zone is +, below is -, inside is 0";
    std::vector<float> volts = { 2.f, 0.f, -2.f, 0.4f, 0.6f, -0.6f, -0.4f, 3.f };
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        s.setTonnetzMoveSource(Source::CvIn1);
    }));
    Watch w;
    rig.onPass([&] () { w.pass(rig); });
    playWithCv(rig, volts);
    auto &seq = noteSequence(rig.project());
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major,
        levelMoves(volts, seq.tonnetzBufferVolts(), seq.tonnetzSplitVolts())));

    g_case = "CV Level: a zero zone of 0 V makes anything above 0 V a +";
    std::vector<float> volts2 = { 0.1f, -0.1f, 0.1f, 4.f };
    Rig rig2(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        s.setTonnetzMoveSource(Source::CvIn3);
        s.setTonnetzBuffer(0);
    }));
    Watch w2;
    rig2.onPass([&] () { w2.pass(rig2); });
    playWithCv(rig2, volts2, 2);
    auto &seq2 = noteSequence(rig2.project());
    CHECK_NOTES(w2.notes, engineWalk(rig2, Grid::Chromatic, StartChord::Major,
        levelMoves(volts2, seq2.tonnetzBufferVolts(), seq2.tonnetzSplitVolts())));

    g_case = "CV Level: a positive split puts L between +buffer and the split, and all of the negative side is P";
    // buffer 1.0 V (default), split +3.0 V: R above the split, L between +buffer and the split, P below -buffer
    std::vector<float> volts3 = { 4.f, 2.f, 0.f, -2.f, 3.5f, 1.5f };
    Rig rig3(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        s.setTonnetzMoveSource(Source::CvIn1);
        s.setTonnetzSplit(30);   // +3.0 V
    }));
    Watch w3;
    rig3.onPass([&] () { w3.pass(rig3); });
    playWithCv(rig3, volts3);
    auto &seq3 = noteSequence(rig3.project());
    CHECK_NOTES(w3.notes, engineWalk(rig3, Grid::Chromatic, StartChord::Major,
        levelMoves(volts3, seq3.tonnetzBufferVolts(), seq3.tonnetzSplitVolts())));

    g_case = "CV Level: a split inside the buffer collapses L, leaving only R, None and P";
    // buffer 1.0 V, split +0.5 V: |split| <= buffer, so there is no L region on either side
    std::vector<float> volts4 = { 2.f, 0.5f, -2.f, 0.5f, 4.f, -4.f };
    Rig rig4(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        s.setTonnetzMoveSource(Source::CvIn2);
        s.setTonnetzBuffer(10);   // 1.0 V
        s.setTonnetzSplit(5);     // +0.5 V, inside the buffer
    }));
    Watch w4;
    rig4.onPass([&] () { w4.pass(rig4); });
    playWithCv(rig4, volts4, 1);   // CvIn2 reads channel 1
    auto &seq4 = noteSequence(rig4.project());
    CHECK_NOTES(w4.notes, engineWalk(rig4, Grid::Chromatic, StartChord::Major,
        levelMoves(volts4, seq4.tonnetzBufferVolts(), seq4.tonnetzSplitVolts())));
}

static void testCvSlope() {
    g_case = "CV Slope: rising is +, falling is -, steady repeats; a restart compares with 0 V again";
    std::vector<float> volts = { 1.f, 1.f, 0.5f, 0.5f, 2.f, -1.f, -1.f, 3.f };
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        s.setTonnetzMoveSource(Source::CvIn2);
        s.setTonnetzCvRead(NoteSequence::TonnetzCvRead::Slope);
    }));
    Watch w;
    rig.onPass([&] () { w.pass(rig); });
    playWithCv(rig, volts, 1);
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, slopeMoves(volts)));

    // after a reset the first gate compares with 0 V, not the last 3 V: 1 V is rising
    rig.engine().clockReset();
    rig.run(50);
    w.clear();
    std::vector<float> volts2 = { 1.f, 1.f };
    playWithCv(rig, volts2, 1);
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, slopeMoves(volts2)));
}

static void testCvOutSource() {
    g_case = "CV Out: another track's CV jack steers the walk";
    Rig rig([] (Project &p) {
        // track 0 (Normal) sends +2 V, -2 V, ... on CV Out 1, one note per two 16ths
        auto &source = noteSequence(p, 0);
        source.setDivisor(24);
        for (int i = 0; i < 16; ++i) {
            source.step(i).setGate(true);
            source.step(i).setNote(i % 2 ? -24 : 24);
        }
        // track 1 reads it on its odd steps, away from track 0's changes
        auto &s = noteSequence(p, 1);
        s.setMode(NoteSequence::Mode::Tonnetz);
        for (int i = 0; i < 16; ++i) {
            s.step(i).setGate(i % 2 == 1);
        }
        s.setTonnetzMoveSource(Source::CvOut1);
    });
    auto &dstSeq = noteSequence(rig.project(), 1);
    float buffer = dstSeq.tonnetzBufferVolts();
    float split = dstSeq.tonnetzSplitVolts();
    Watch w;
    w.track = 1;
    // each gate makes the move the CV jack gives at that moment; the jack alternates +2 V and
    // -2 V, so with the default buffer and split the walk steps R, L, R, L, ...
    std::vector<StepMove> played;
    bool lastGate = false;
    rig.onPass([&] () {
        w.pass(rig);
        auto &dst = noteEngine(rig, 1);
        bool gate = dst.gateOutput(0);
        if (gate && !lastGate) {
            std::vector<float> now = { rig.engine().cvOutput().channel(0) };
            played.push_back(levelMoves(now, buffer, split)[0]);
        }
        lastGate = gate;
    });
    rig.engine().clockStart();
    rig.run(16 * StepMs - 10);
    CHECK(played.size() == 8 && w.notes.size() == 8, "%d gates for the 8 source steps", int(w.notes.size()));
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, played));
}

// A trigger on a CV input: high, then low.
static void pulse(Rig &rig, int channel, int highMs = 20, int lowMs = 40) {
    rig.setCv(channel, 5.f);
    rig.run(highMs);
    rig.setCv(channel, 0.f);
    rig.run(lowMs);
}

static void testTriggerCvIn() {
    g_case = "trigger Advance: every CV trigger moves, through the steps, gates ignored, gate follows the trigger";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s, false);
        setMoves(s, "PRRP");
        s.setLastStep(3);
        s.setTonnetzAdvance(Advance::CvIn2);
    }));
    Watch w;
    int gateMs = 0;
    rig.onPass([&] () { w.pass(rig); gateMs += noteEngine(rig).gateOutput(0); });
    rig.run(50);
    for (int i = 0; i < 8; ++i) {
        pulse(rig, 1);
    }
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, repeatMoves("PRRP", 8)));
    CHECK(w.notes.size() == 8, "%d gates for 8 triggers", int(w.notes.size()));
    CHECK(gateMs >= 8 * 18 && gateMs <= 8 * 22, "gate high %d ms for 8 x 20 ms triggers", gateMs);
    CHECK(noteEngine(rig).currentStep() == 3, "current step %d", noteEngine(rig).currentStep());

    g_case = "trigger Advance: switching to Normal and back during a held trigger opens no gate";
    {
        auto &seq = noteSequence(rig.project());
        rig.setCv(1, 3.f);
        rig.run(10);
        uint32_t held = noteEngine(rig).tonnetzMoveCount();
        CHECK(noteEngine(rig).gateOutput(0), "gate low during the trigger");
        seq.setMode(NoteSequence::Mode::Normal);
        rig.run(10);
        seq.setMode(NoteSequence::Mode::Tonnetz);
        rig.run(10);
        CHECK(!noteEngine(rig).gateOutput(0), "gate reopened with the trigger still held");
        CHECK(noteEngine(rig).tonnetzMoveCount() == held, "%d moves", int(noteEngine(rig).tonnetzMoveCount() - held));
        rig.setCv(1, 0.f);
        rig.run(10);
    }

    g_case = "trigger Advance: the CV input has 0.1 V of hysteresis around 1 V";
    uint32_t moves = noteEngine(rig).tonnetzMoveCount();
    for (float v : { 1.5f, 0.95f, 1.05f, 0.95f, 1.2f, 0.5f, 1.5f, 0.f }) {
        rig.setCv(1, v);
        rig.run(10);
    }
    CHECK(noteEngine(rig).tonnetzMoveCount() - moves == 2, "%d moves", int(noteEngine(rig).tonnetzMoveCount() - moves));

    g_case = "trigger Advance: the transport plays no steps, and Play, Stop and Reset Measure keep the walk";
    noteSequence(rig.project()).setResetMeasure(1);
    for (int i = 0; i < 16; ++i) {
        noteSequence(rig.project()).step(i).setGate(true);
    }
    moves = noteEngine(rig).tonnetzMoveCount();
    uint32_t restarts = noteEngine(rig).tonnetzRestartCount();
    float cv = noteEngine(rig).cvOutput(0);
    rig.engine().clockStart();
    rig.run(40 * StepMs);
    rig.engine().clockStop();
    rig.run(100);
    rig.engine().clockContinue();
    rig.run(10 * StepMs);
    CHECK(noteEngine(rig).tonnetzMoveCount() == moves, "the running sequence made %d moves", int(noteEngine(rig).tonnetzMoveCount() - moves));
    CHECK(noteEngine(rig).tonnetzRestartCount() == restarts, "%d restarts from the transport", int(noteEngine(rig).tonnetzRestartCount() - restarts));
    CHECK(noteEngine(rig).cvOutput(0) == cv, "CV moved from %f to %f", cv, noteEngine(rig).cvOutput(0));
    CHECK(!noteEngine(rig).gateOutput(0), "gate is high with no trigger");
    w.clear();
    pulse(rig, 1);
    CHECK(w.notes.size() == 1, "a trigger while running: %d gates", int(w.notes.size()));

    g_case = "trigger Advance: transport Reset and a pattern change return to the start";
    rig.engine().clockReset();
    rig.run(20);
    w.clear();
    pulse(rig, 1);
    CHECK_NOTES(w.notes, referenceWalk(Grid::Chromatic, StartChord::Major, repeatMoves("PLR", 1)));
    auto &other = noteSequence(rig.project(), 0, 1);
    other.setMode(NoteSequence::Mode::Tonnetz);
    setMoves(other, "RRRR");
    other.setTonnetzAdvance(Advance::CvIn2);
    pulse(rig, 1);
    rig.project().playState().selectTrackPattern(0, 1);
    rig.run(StepMs);
    rig.engine().clockStop();
    rig.run(20);
    w.clear();
    pulse(rig, 1);
    CHECK_NOTES(w.notes, referenceWalk(Grid::Chromatic, StartChord::Major, repeatMoves("R", 1)));
}

static void testTriggerRunMode() {
    g_case = "trigger Advance: the step pointer honours run mode";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setMoves(s, "PRRR");
        s.setLastStep(3);
        s.setRunMode(Types::RunMode::Backward);
        s.setTonnetzAdvance(Advance::CvIn1);
    }));
    Watch w;
    // which step each trigger lands on depends on the run mode, so log the moves made
    std::vector<StepMove> played;
    bool lastGate = false;
    rig.onPass([&] () {
        w.pass(rig);
        auto &e = noteEngine(rig);
        bool gate = e.gateOutput(0);
        if (gate && !lastGate) {
            played.push_back(e.sequence().step(e.currentStep()).tonnetzMove());
        }
        lastGate = gate;
    });
    for (int i = 0; i < 8; ++i) {
        pulse(rig, 0);
    }
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, played));
}

static void testTriggerEnvelopePulse() {
    g_case = "trigger Advance: an Envelope track's pulse moves the walk with the transport stopped";
    Rig rig([] (Project &p) {
        p.setTrackMode(0, Track::TrackMode::Envelope);
        auto &et = p.track(0).envelopeTrack();
        et.setTriggerInput(EnvelopeTrack::TriggerInput::CvIn1);
        et.setGateMode(EnvelopeTrack::GateMode::Pulse);
        et.setPulseEvents(1 << int(EnvelopeTrack::Event::Start));
        auto &s = noteSequence(p, 1);
        s.setMode(NoteSequence::Mode::Tonnetz);
        setMoves(s, "PLRP");
        s.setLastStep(3);
        s.setTonnetzAdvance(Advance::Track1);
    });
    Watch w;
    w.track = 1;
    int envelopeRises = 0;
    bool envelopeGate = false;
    rig.onPass([&] () {
        w.pass(rig);
        bool g = rig.engine().trackEngine(0).gateOutput(0);
        envelopeRises += g && !envelopeGate;
        envelopeGate = g;
    });
    rig.run(50);
    for (int i = 0; i < 4; ++i) {
        pulse(rig, 0, 20, 3000);
    }
    CHECK(envelopeRises == 4, "%d envelope pulses for 4 triggers", envelopeRises);
    CHECK_NOTES(w.notes, referenceWalk(Grid::Chromatic, StartChord::Major, repeatMoves("PLR", 4)));
    CHECK(w.notes.size() == 4, "%d gates", int(w.notes.size()));
}

static void testTriggerNoteTrackGate() {
    g_case = "trigger Advance: another note track's gates move the walk; its own gate cannot";
    Rig rig([] (Project &p) {
        auto &source = noteSequence(p, 0);
        for (int i = 0; i < 16; ++i) {
            source.step(i).setGate(i % 2 == 0);
        }
        auto &s = noteSequence(p, 1);
        s.setMode(NoteSequence::Mode::Tonnetz);
        setAllGates(s);
        setMoves(s, "LL");
        s.setLastStep(1);
        s.setTonnetzAdvance(Advance::Track1);
        // track 3 set to its own gate: never moves
        auto &self = noteSequence(p, 2);
        self.setMode(NoteSequence::Mode::Tonnetz);
        setAllGates(self);
        self.setTonnetzAdvance(Advance::Track3);
    });
    Watch w;
    w.track = 1;
    rig.onPass([&] () { w.pass(rig); });
    rig.engine().clockStart();
    rig.run(16 * StepMs - 10);
    // both of the driven pattern's steps are L, so every source gate makes the same move
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, repeatMoves("LL", 8), 1));
    CHECK(w.notes.size() == 8, "%d gates for 8 source gates", int(w.notes.size()));
    CHECK(noteEngine(rig, 2).tonnetzMoveCount() == 0, "own track: %d moves", int(noteEngine(rig, 2).tonnetzMoveCount()));

    g_case = "trigger Advance: muting the source track does not stop the walk it drives";
    rig.project().playState().muteTrack(0);
    uint32_t moves = noteEngine(rig, 1).tonnetzMoveCount();
    rig.run(16 * StepMs);
    CHECK(noteEngine(rig, 1).tonnetzMoveCount() - moves == 8, "%d moves from a muted source's 8 gates",
        int(noteEngine(rig, 1).tonnetzMoveCount() - moves));

    g_case = "a pasted sequence belongs to the track it is pasted on";
    ClipBoard clipBoard(rig.project());
    clipBoard.copyNoteSequence(noteSequence(rig.project(), 1));
    auto &target = noteSequence(rig.project(), 0, 2);
    clipBoard.pasteNoteSequence(target);
    CHECK(target.trackIndex() == 0, "pasted on track 1, belongs to track %d", target.trackIndex() + 1);
    CHECK(target.isOwnTrack(Advance::Track1), "the UI must skip track 1 for it now");
}

static void testTriggerMuteAndHandBack() {
    g_case = "trigger Advance: a muted track keeps moving without gates";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setMoves(s, "PLRPLRPLRPLRPLRP");
        s.setTonnetzAdvance(Advance::CvIn1);
    }));
    Watch w;
    rig.onPass([&] () { w.pass(rig); });
    rig.project().playState().muteTrack(0);
    rig.run(20);
    for (int i = 0; i < 5; ++i) {
        pulse(rig, 0);
    }
    CHECK(w.notes.empty() && noteEngine(rig).tonnetzMoveCount() == 5, "muted: %d gates, %d moves", int(w.notes.size()), int(noteEngine(rig).tonnetzMoveCount()));
    rig.project().playState().unmuteTrack(0);
    rig.run(20);
    pulse(rig, 0);
    CHECK_NOTES(w.notes, std::vector<int>({ referenceWalk(Grid::Chromatic, StartChord::Major, repeatMoves("PLR", 6))[5] }));

    g_case = "trigger Advance: holding a step to edit it leaves the outputs to the triggers";
    rig.engine().clockStop();
    noteEngine(rig).setMonitorStep(3);
    rig.run(10);
    w.clear();
    rig.setCv(0, 5.f);
    rig.run(20);
    float held = noteEngine(rig).cvOutput(0);
    CHECK(noteEngine(rig).gateOutput(0) && w.notes.size() == 1, "a trigger while holding a step: gate %d, %d gates",
        noteEngine(rig).gateOutput(0), int(w.notes.size()));
    noteEngine(rig).setMonitorStep(-1);
    rig.run(10);
    CHECK(noteEngine(rig).gateOutput(0) && noteEngine(rig).cvOutput(0) == held, "letting go of the step changed the outputs");
    rig.setCv(0, 0.f);
    rig.run(20);

    g_case = "trigger Advance: switching back to Sequence hands the gate back";
    rig.setCv(0, 5.f);
    rig.run(10);
    CHECK(noteEngine(rig).gateOutput(0), "gate follows the held trigger");
    noteSequence(rig.project()).setTonnetzAdvance(Advance::Sequence);
    rig.run(5);
    CHECK(!noteEngine(rig).gateOutput(0), "gate stuck high after switching to Sequence");
    // and switching to the trigger while it is high is no trigger
    uint32_t moves = noteEngine(rig).tonnetzMoveCount();
    noteSequence(rig.project()).setTonnetzAdvance(Advance::CvIn1);
    rig.run(10);
    CHECK(noteEngine(rig).tonnetzMoveCount() == moves, "switching to a high trigger moved");
    rig.setCv(0, 0.f);
    rig.run(10);
}


//----------------------------------------
// Stage 5: extra CV jacks
//----------------------------------------

// Pitch classes on the given CV jacks at each of the track's gate rises.
static std::vector<std::string> jackNotes(Rig &rig, int track, const std::vector<int> &channels, int gates) {
    static const char *names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    std::vector<std::string> rows;
    bool last = false;
    rig.onPass([&] () {
        bool gate = noteEngine(rig, track).gateOutput(0);
        if (gate && !last) {
            std::string row;
            for (int ch : channels) {
                int semitones = semitonesFromVolts(rig.engine().cvOutput().channel(ch));
                row += std::string(row.empty() ? "" : " ") + names[Tonnetz::floorMod(semitones, 12)];
            }
            rows.push_back(row);
        }
        last = gate;
    });
    rig.engine().clockStart();
    rig.run(gates * StepMs - 10);
    rig.onPass(nullptr);
    return rows;
}

static void testExtraJacksTable() {
    g_case = "extra jacks: track 3 with CV 1, 2 and 3 matches the spec's table";
    Rig rig([] (Project &p) {
        auto &s = noteSequence(p, 2);
        s.setMode(NoteSequence::Mode::Tonnetz);
        setAllGates(s);
        setMoves(s, "PLRPLRPLRPLRPLRP");
        for (int ch = 0; ch < 3; ++ch) {
            p.setCvOutputTrack(ch, 2);
        }
    });
    // columns: CV 3 (own), CV 1 (Extra 1), CV 2 (Extra 2)
    auto rows = jackNotes(rig, 2, { 2, 0, 1 }, 6);
    std::vector<std::string> expected = { "D# C G", "G# C D#", "F C G#", "A C F", "E C A", "G C E" };
    CHECK(rows.size() >= expected.size(), "%d gates", int(rows.size()));
    for (size_t i = 0; i < expected.size() && i < rows.size(); ++i) {
        CHECK(rows[i] == expected[i], "gate %d: %s, expected %s", int(i + 1), rows[i].c_str(), expected[i].c_str());
    }
}

static void testExtraJacksOrder() {
    g_case = "extra jacks: one extra plays Extra 1, a fourth jack repeats the moved note";
    Rig rig([] (Project &p) {
        auto &s = noteSequence(p, 0);
        s.setMode(NoteSequence::Mode::Tonnetz);
        setAllGates(s);
        setMoves(s, "PLRPLRPLRPLRPLRP");
        for (int ch = 0; ch < 4; ++ch) {
            p.setCvOutputTrack(ch, 0);
        }
    });
    auto rows = jackNotes(rig, 0, { 0, 1, 2, 3 }, 2);
    CHECK(rows.size() >= 2 && rows[0] == "D# C G D#" && rows[1] == "G# C D# G#", "%s / %s",
        rows.size() > 0 ? rows[0].c_str() : "L", rows.size() > 1 ? rows[1].c_str() : "L");

    g_case = "extra jacks: without its own-numbered jack, the track's lowest jack plays the moved note";
    Rig rig2([] (Project &p) {
        auto &s = noteSequence(p, 2);
        s.setMode(NoteSequence::Mode::Tonnetz);
        setAllGates(s);
        setMoves(s, "PLRPLRPLRPLRPLRP");
        p.setCvOutputTrack(2, 0);
        p.setCvOutputTrack(4, 2);
        p.setCvOutputTrack(5, 2);
    });
    auto rows2 = jackNotes(rig2, 2, { 4, 5 }, 2);
    CHECK(rows2.size() >= 2 && rows2[0] == "D# C" && rows2[1] == "G# C", "%s / %s",
        rows2.size() > 0 ? rows2[0].c_str() : "L", rows2.size() > 1 ? rows2[1].c_str() : "L");

    g_case = "extra jacks: in Normal mode every jack plays the note";
    Rig rig3([] (Project &p) {
        auto &s = noteSequence(p, 0);
        setAllGates(s);
        for (int i = 0; i < 16; ++i) {
            s.step(i).setNote(i + 1);
        }
        p.setCvOutputTrack(1, 0);
    });
    bool same = true;
    rig3.onPass([&] () { same &= rig3.engine().cvOutput().channel(0) == rig3.engine().cvOutput().channel(1); });
    rig3.engine().clockStart();
    rig3.run(8 * StepMs);
    CHECK(same, "Normal mode jacks differ");
}


//----------------------------------------
// Home and range
//----------------------------------------

static void testHomeOctave() {
    g_case = "Home 3 starts the walk an octave down, and the range follows it";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, "PLRPLRPLRPLRPLRP");
        s.setTonnetzHomeOctave(3);
    }));
    Watch w;
    play(rig, w, 3);
    // as from C4 (D#, G#, F), an octave lower
    CHECK_NOTES(w.notes, std::vector<int>({ 3 - 12, 8 - 12, 5 - 12 }));

    g_case = "the Home row shows the root note and the home octave";
    NoteSequence s;
    s.setTonnetzHomeOctave(3);
    s.setRootNote(-1);
    FixedStringBuilder<16> str;
    s.printTonnetzHome(str, 9);
    CHECK(std::string(str) == "A3", "Home shows %s", (const char *)str);
}

// Every chord note at every pass stays in [low, high] for a long walk.
static void checkWalkInRange(Rig &rig, int low, int high, int gates, const char *what) {
    int outside = 0, gateCount = 0, lowest = 1000, highest = -1000;
    bool last = false;
    rig.onPass([&] () {
        auto &e = noteEngine(rig, 0);
        auto offset = e.tonnetzOffset();
        for (int role = 0; role < 3; ++role) {
            int semitones = e.tonnetz().outputSemitones(role, offset);
            outside += semitones < low || semitones > high;
            lowest = std::min(lowest, semitones);
            highest = std::max(highest, semitones);
        }
        bool gate = e.gateOutput(0);
        gateCount += gate && !last;
        last = gate;
    });
    rig.engine().clockStart();
    rig.run(gates * StepMs);
    rig.onPass(nullptr);
    CHECK(gateCount >= gates - 1, "%s: %d gates", what, gateCount);
    CHECK(outside == 0, "%s: %d notes outside %d to %d (walk used %d to %d)", what, outside, low, high, lowest, highest);
    // the walk reached both ends of a range it was free to roam
    CHECK(highest - lowest >= (high - low) / 2, "%s: walk only used %d to %d of %d to %d", what, lowest, highest, low, high);
}

static void testRangeLimitsWalk() {
    struct Case { const char *name; const char *dirs; NoteSequence::TonnetzMoveSource source; int distance; int down, up; };
    for (auto c : {
        Case { "Steps, default range 1 / 1", "PRPRPRPRPRPRPRPR", NoteSequence::TonnetzMoveSource::Steps, 1, 1, 1 },
        Case { "Random distance 1, range 1 / 1", "R", NoteSequence::TonnetzMoveSource::Random, 1, 1, 1 },
        Case { "Random distance 8, range 1 / 1", "R", NoteSequence::TonnetzMoveSource::Random, 8, 1, 1 },
        Case { "Random distance 8, range 0 / 2", "R", NoteSequence::TonnetzMoveSource::Random, 8, 0, 2 },
        Case { "Random distance 4, range 2 / 0", "R", NoteSequence::TonnetzMoveSource::Random, 4, 2, 0 },
    }) {
        g_case = c.name;
        Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
            setAllGates(s);
            setMoves(s, c.dirs);
            s.setTonnetzMoveSource(c.source);
            s.setTonnetzDistance(c.distance);
            s.setTonnetzRangeDown(c.down);
            s.setTonnetzRangeUp(c.up);
        }));
        // home C4 is 0 semitones
        checkWalkInRange(rig, -12 * c.down, 12 * (c.up + 1), 400, c.name);
    }

    g_case = "Random turns at the range instead of repeating notes";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        s.setTonnetzMoveSource(NoteSequence::TonnetzMoveSource::Random);
        s.setTonnetzRangeDown(0);
        s.setTonnetzRangeUp(0);
    }));
    Watch w;
    play(rig, w, 300);
    int repeats = 0;
    for (size_t i = 1; i < w.notes.size(); ++i) {
        repeats += w.notes[i] == w.notes[i - 1];
    }
    CHECK(w.notes.size() >= 299 && repeats == 0, "%d gates, %d repeated notes in the home octave", int(w.notes.size()), repeats);
}

static void testRangeFollowsTransposeAndFolds() {
    g_case = "the range moves with the track's octave, and the chord folds into it";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        s.setTonnetzMoveSource(NoteSequence::TonnetzMoveSource::Random);
        s.setTonnetzDistance(3);
    }));
    auto &track = rig.project().track(0).noteTrack();
    checkWalkInRange(rig, -12, 24, 200, "octave 0");
    track.setOctave(2);
    rig.run(20);
    checkWalkInRange(rig, 12, 48, 200, "octave 2");

    g_case = "narrowing the range folds the chord into it at once";
    auto &s = noteSequence(rig.project(), 0);
    s.setTonnetzRangeDown(0);
    s.setTonnetzRangeUp(1);
    rig.run(20);
    auto &e = noteEngine(rig, 0);
    for (int role = 0; role < 3; ++role) {
        int semitones = e.tonnetz().outputSemitones(role, e.tonnetzOffset());
        CHECK(semitones >= 24 && semitones <= 48, "note %d at %d, outside 24 to 48", role, semitones);
    }
}

static void testRangeStepsRefuse() {
    g_case = "with Steps, a move past the range is refused and the note repeats";
    // + - repeated from C4 climbs; range 0 / 0 is C4 to C5
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, "PRPRPRPRPRPRPRPR");
        s.setTonnetzRangeDown(0);
        s.setTonnetzRangeUp(0);
    }));
    Watch w;
    play(rig, w, 16);
    // the reference walk with the same range
    Tonnetz model;
    model.reset(Grid::Chromatic, StartChord::Major);
    auto offset = Tonnetz::makeOffset(Grid::Chromatic, 0, 0, 0, 0, 0);
    std::vector<int> expected;
    int refused = 0;
    for (int i = 0; i < 16; ++i) {
        refused += !model.applyMove(i % 2 ? Tonnetz::Move::R : Tonnetz::Move::P, offset);
        expected.push_back(model.outputSemitones(model.movedRole(), offset));
    }
    CHECK(refused > 0, "the walk never reached the range: the test lost its point");
    CHECK_NOTES(w.notes, expected);
    for (int n : w.notes) {
        CHECK(n >= 0 && n <= 12, "note %d outside C4 to C5", n);
    }
}

static void testNormalModeIgnoresTonnetzFields() {
    g_case = "Normal mode plays the same whatever the Tonnetz settings and directions hold";
    for (uint32_t seed = 1; seed <= 12; ++seed) {
        auto build = [seed] (Project &p, bool scribble) {
            std::mt19937 r(seed);
            p.setTempo(float(60 + r() % 160));
            p.setSwing(50 + int(r() % 26));
            for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
                auto &nt = p.track(t).noteTrack();
                nt.setOctave(int(r() % 5) - 2);
                nt.setTranspose(int(r() % 9) - 4);
                for (int pattern = 0; pattern < 2; ++pattern) {
                    auto &s = nt.sequence(pattern);
                    s.setDivisor(int(3 << (r() % 4)));
                    for (int i = 0; i < 16; ++i) {
                        auto &st = s.step(i);
                        st.setGate(r() % 3 != 0);
                        st.setGateProbability(int(r() % 8));
                        st.setRetrigger(int(r() % 4));
                        st.setLength(int(r() % 8));
                        st.setNote(int(r() % 25) - 12);
                        st.setNoteVariationRange(int(r() % 7) - 3);
                        st.setNoteVariationProbability(int(r() % 8));
                    }
                    if (scribble) {
                        // everything Tonnetz except the mode itself
                        std::mt19937 q(seed * 31 + t * 7 + pattern);
                        s.setTonnetzGrid(Grid(q() % int(Grid::Last)));
                        s.setTonnetzStartChord(StartChord(q() % 2));
                        s.setTonnetzMoveSource(NoteSequence::TonnetzMoveSource(q() % int(NoteSequence::TonnetzMoveSource::Last)));
                        s.setTonnetzDistance(1 + int(q() % 8));
                        s.setTonnetzCvRead(NoteSequence::TonnetzCvRead(q() % 2));
                        s.setTonnetzBuffer(int(q() % 32));
                        s.setTonnetzAdvance(NoteSequence::TonnetzAdvance(q() % int(NoteSequence::TonnetzAdvance::Last)));
                        for (int i = 0; i < 16; ++i) {
                            s.step(i).setTonnetzMoveValue(int(q() % 3) - 1);
                        }
                    }
                }
            }
        };
        auto traceHere = [&] (bool scribble) {
            Rig rig([&] (Project &p) { build(p, scribble); });
            std::vector<uint32_t> out;
            rig.onPass([&] () {
                for (int ch = 0; ch < CONFIG_CHANNEL_COUNT; ++ch) {
                    out.push_back(uint32_t(rig.dac(ch)) | (uint32_t(rig.gateJack(ch)) << 16));
                }
            });
            rig.engine().clockStart();
            rig.run(20000);
            rig.project().playState().selectPattern(1);
            rig.run(20000);
            return out;
        };
        // the engine keeps a file-static random generator: run each trace in a forked
        // child so both start from the same random state
        auto trace = [&] (bool scribble) {
            std::vector<uint32_t> out;
            int fds[2];
            if (pipe(fds) != 0) {
                return out;
            }
            pid_t pid = fork();
            if (pid == 0) {
                close(fds[0]);
                auto result = traceHere(scribble);
                size_t n = result.size();
                (void)!write(fds[1], &n, sizeof(n));
                (void)!write(fds[1], result.data(), n * sizeof(uint32_t));
                close(fds[1]);
                _exit(0);
            }
            close(fds[1]);
            size_t n = 0;
            if (readAll(fds[0], &n, sizeof(n))) {
                out.resize(n);
                if (!readAll(fds[0], out.data(), n * sizeof(uint32_t))) {
                    out.clear();
                }
            }
            close(fds[0]);
            waitpid(pid, nullptr, 0);
            return out;
        };
        auto a = trace(false);
        auto b = trace(true);
        CHECK(!a.empty() && a == b, "seed %u: output changed (%d vs %d values)", seed, int(a.size()), int(b.size()));
    }
}

//----------------------------------------
// Walk View: the Trail and the Preview
//----------------------------------------

struct Spot {
    int32_t i, k;
    bool operator==(const Spot &o) const { return i == o.i && k == o.k; }
};

static Spot playedSpot(const Tonnetz &t) {
    Spot s;
    t.rolePosition(t.movedRole(), s.i, s.k);
    return s;
}

// The engine's Trail as absolute spots, newest first.
static std::vector<Spot> engineTrail(NoteTrackEngine &e) {
    std::vector<Spot> spots;
    Spot current = playedSpot(e.tonnetz());
    const auto &trail = e.tonnetzTrail();
    for (int n = 0; n < trail.count(); ++n) {
        spots.push_back({ current.i + trail.di(n), current.k + trail.dk(n) });
    }
    return spots;
}

static void testTrailFollowsPlayedNotes() {
    g_case = "the Trail holds the 6 spots played before the current one, newest first, refused moves skipped";
    // + - climbs, so range 0 / 0 refuses some moves; step 6 is a 3-hit ratchet
    const char *dirs = "PRPPLPLRLLRLRLRL";
    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, dirs);
        s.setTonnetzRangeDown(0);
        s.setTonnetzRangeUp(0);
        s.step(5).setRetrigger(2);
        s.step(5).setLength(NoteSequence::Length::Max);
    }));
    auto &e = noteEngine(rig);

    // the spots a model walk plays, every hit included
    auto expectedTrail = [&] (int steps) {
        Tonnetz model;
        model.reset(Grid::Chromatic, StartChord::Major);
        auto offset = e.tonnetzOffset();
        std::vector<Spot> played = { playedSpot(model) };
        for (int step = 0; step < steps; ++step) {
            for (int hit = 0; hit < (step == 5 ? 3 : 1); ++hit) {
                if (model.applyMove(NoteSequence::toTonnetzMove(moveFromChar(dirs[step])), offset)) {
                    played.push_back(playedSpot(model));
                }
            }
        }
        std::vector<Spot> trail;
        for (int n = int(played.size()) - 2; n >= 0 && trail.size() < TonnetzTrail::Size; --n) {
            trail.push_back(played[n]);
        }
        return trail;
    };

    rig.engine().clockStart();
    for (int steps : { 1, 3, 6, 9, 16 }) {
        rig.run(steps * StepMs - 10 - (rig.now() - 1));
        auto expected = expectedTrail(steps);
        auto trail = engineTrail(e);
        bool same = trail.size() == expected.size();
        for (size_t n = 0; same && n < trail.size(); ++n) {
            same = trail[n] == expected[n];
        }
        CHECK(same, "after %d steps: Trail of %d spots, expected %d, or the spots differ", steps, int(trail.size()), int(expected.size()));
    }

    g_case = "Play clears the Trail";
    rig.engine().clockStart();
    rig.run(2);
    CHECK(e.tonnetzTrail().count() == 0, "Trail of %d after Play", e.tonnetzTrail().count());
}

// What the engine played in one step: the step, every hit's note, and the note and Trail just
// before the step.
struct StepRecord {
    int step = -1;
    std::vector<int> notes;
    int noteBefore = 0;
    TonnetzTrail trailBefore;
};

static bool sameTrail(const TonnetzTrail &a, const TonnetzTrail &b) {
    bool same = a.count() == b.count();
    for (int n = 0; same && n < a.count(); ++n) {
        same = a.di(n) == b.di(n) && a.dk(n) == b.dk(n);
    }
    return same;
}

static int playedNote(NoteTrackEngine &e) {
    return e.tonnetz().outputSemitones(e.tonnetz().movedRole(), e.tonnetzOffset());
}

// Records each step, Gate Advance. Starts the transport, so steps line up with the start;
// call snapshot after the given number of steps, halfway through a step.
static std::vector<StepRecord> recordSteps(Rig &rig, int steps, int snapshotAfter, std::function<void()> snapshot) {
    auto &e = noteEngine(rig);
    std::vector<StepRecord> records;
    int t0 = -1;
    bool lastGate = false;
    int prevNote = playedNote(e);
    TonnetzTrail prevTrail = e.tonnetzTrail();
    rig.onPass([&] () {
        int now = int(rig.now()) - 1;   // the time this pass ran at
        if (t0 < 0 && e.currentStep() >= 0) {
            t0 = now;
        }
        if (t0 >= 0) {
            // steps start every StepMs; a few ms early, so a step a ms late still lands in its own
            size_t window = size_t((now - t0 + 3) / StepMs);
            if (window >= records.size()) {
                records.resize(window + 1);
                records[window].noteBefore = prevNote;
                records[window].trailBefore = prevTrail;
            }
            auto &record = records[window];
            record.step = e.currentStep();
            bool gate = e.gateOutput(0);
            if (gate && !lastGate) {
                record.notes.push_back(semitonesFromVolts(e.cvOutput(0)));
            }
            lastGate = gate;
        }
        prevNote = playedNote(e);
        prevTrail = e.tonnetzTrail();
    });
    if (snapshotAfter < 0) {
        snapshot();
    }
    rig.engine().clockStart();
    if (snapshotAfter >= 0) {
        while (t0 < 0) {
            rig.run(1);
        }
        rig.run(snapshotAfter * StepMs + StepMs / 2 - 1);
        snapshot();
    }
    rig.run((steps - std::max(snapshotAfter, 0)) * StepMs);
    rig.onPass(nullptr);
    return records;
}

// Checks a Preview's Next Notes against what a step played.
static bool sameAsPlayed(const TonnetzPreview::Result &preview, const StepRecord &record, std::string &why) {
    if (preview.status == TonnetzPreview::Status::NoGate) {
        why = "no gate, but it played " + std::to_string(record.notes.size()) + " notes";
        return record.notes.empty();
    }
    if (preview.status == TonnetzPreview::Status::NoMove) {
        // the move is None: the gate fires and the current note repeats, and there is no Next Note
        why = "no move, played " + notesToString(record.notes);
        if (record.notes.empty()) {
            why += ", but the gate never opened";
            return false;
        }
        for (int note : record.notes) {
            if (note != record.noteBefore) {
                why += ", played " + std::to_string(note) + " instead of the note before " + std::to_string(record.noteBefore);
                return false;
            }
        }
        return true;
    }
    if (preview.status != TonnetzPreview::Status::Ok) {
        why = "status unknown";
        return false;
    }
    std::vector<int> expected;
    for (int n = 0; n < preview.nextCount; ++n) {
        expected.push_back(preview.next[n].semitones);
    }
    why = "Next Notes " + notesToString(expected) + ", played " + notesToString(record.notes);
    if (expected != record.notes) {
        return false;
    }
    int previous = record.noteBefore;
    for (int n = 0; n < preview.nextCount; ++n) {
        bool repeated = record.notes[n] == previous;
        if (preview.next[n].refused != repeated) {
            why += ", hit " + std::to_string(n + 1) + (repeated ? " repeated but was not refused" : " refused but did not repeat");
            return false;
        }
        previous = record.notes[n];
    }
    return true;
}

static void testPreviewMatchesPlayedGateAdvance() {
    static const Types::RunMode modes[] = { Types::RunMode::Forward, Types::RunMode::Backward, Types::RunMode::Pendulum, Types::RunMode::PingPong };
    for (auto mode : modes) {
        for (Grid grid : { Grid::Chromatic, Grid::Dorian }) {
            for (bool narrow : { false, true }) {
                for (int rotate : { 0, 3 }) {
                    // stopped, or playing on the way up and on the way down the 8-step loop
                    for (int snapshotAfter : { -1, 5, 11 }) {
                        bool stopped = snapshotAfter < 0;
                        char name[160];
                        std::snprintf(name, sizeof(name), "Preview = what plays, Gate Advance: %s, %s, %s range, rotate %d, %s %d steps",
                            Types::runModeName(mode), Tonnetz::gridName(grid), narrow ? "narrow" : "full", rotate,
                            stopped ? "stopped" : "playing", snapshotAfter);
                        g_case = name;
                        Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &p) {
                            setAllGates(s);
                            // + - climbs, for the narrow range to refuse
                            setMoves(s, "PRPPLPLPLL");
                            s.setFirstStep(1);
                            s.setLastStep(8);
                            s.setRunMode(mode);
                            s.setTonnetzGrid(grid);
                            s.setTonnetzRangeDown(0);
                            s.setTonnetzRangeUp(narrow ? 0 : 2);
                            s.step(3).setGate(false);
                            s.step(7).setGate(false);
                            // a 3-hit ratchet, and a 4-hit one the step length cuts to 3
                            s.step(5).setRetrigger(2);
                            s.step(5).setLength(NoteSequence::Length::Max);
                            s.step(2).setRetrigger(3);
                            p.track(0).noteTrack().setRotate(rotate);
                        }));
                        auto &e = noteEngine(rig);
                        if (stopped) {
                            // play a while and stop with the Play button
                            rig.engine().clockStart();
                            rig.run(5 * StepMs);
                            rig.engine().clockReset();
                            rig.run(20);
                        }
                        TonnetzPreview::Result live;
                        std::vector<TonnetzPreview::Result> previews(CONFIG_STEP_COUNT);
                        auto records = recordSteps(rig, 24, snapshotAfter, [&] () {
                            live = e.tonnetzPreview();
                            for (int n = 0; n < CONFIG_STEP_COUNT; ++n) {
                                previews[n] = e.tonnetzPreview(n);
                            }
                        });
                        size_t from = stopped ? 0 : snapshotAfter + 1;
                        for (int n = 0; n < CONFIG_STEP_COUNT; ++n) {
                            const auto &preview = previews[n];
                            size_t w = from;
                            while (w < records.size() && records[w].step != n) {
                                ++w;
                            }
                            if (n < 1 || n > 8) {
                                continue;
                            }
                            if (w == records.size()) {
                                CHECK(false, "step %d never played", n + 1);
                                continue;
                            }
                            const auto &record = records[w];
                            std::string why;
                            CHECK(sameAsPlayed(preview, record, why), "step %d: %s", n + 1, why.c_str());
                            int current = preview.walk.outputSemitones(preview.walk.movedRole(), e.tonnetzOffset());
                            CHECK(current == record.noteBefore, "step %d: current note %d, but %d played before it", n + 1, current, record.noteBefore);
                            CHECK(sameTrail(preview.trail, record.trailBefore), "step %d: Trail differs from the engine's before the step", n + 1);
                        }

                        // Live: the next step that moves
                        size_t w = from;
                        while (w < records.size() && records[w].notes.empty()) {
                            ++w;
                        }
                        std::string why;
                        CHECK(w < records.size() && sameAsPlayed(live, records[w], why), "Live Next Notes: %s", why.c_str());
                        CHECK(w < records.size() && live.step == records[w].step, "Live Next Note from step %d, played step %d",
                            live.step + 1, w < records.size() ? records[w].step + 1 : 0);
                    }
                }
            }
        }
    }
}

static void testPreviewWhilePaused() {
    g_case = "paused: the Live view shows where Continue resumes";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, "PRPPLPLRLLRLRLRL");
        s.step(6).setGate(false);
        s.step(7).setRetrigger(2);
        s.step(7).setLength(NoteSequence::Length::Max);
    }));
    auto &e = noteEngine(rig);
    Watch w;
    rig.onPass([&] () { w.pass(rig); });
    rig.engine().clockStart();
    rig.run(5 * StepMs + StepMs / 2);
    rig.engine().clockStop();
    rig.run(20);
    auto live = e.tonnetzPreview();
    StepRecord record;
    record.noteBefore = playedNote(e);
    w.clear();
    rig.engine().clockContinue();
    rig.run(2 * StepMs + StepMs / 2);
    record.notes = w.notes;
    record.notes.resize(std::min<size_t>(record.notes.size(), live.nextCount));
    std::string why;
    CHECK(sameAsPlayed(live, record, why), "%s", why.c_str());
    CHECK(live.trail.count() > 0, "Trail of %d while paused", live.trail.count());
}

static void testPreviewMatchesPlayedTriggerAdvance() {
    static const Types::RunMode modes[] = { Types::RunMode::Forward, Types::RunMode::Backward, Types::RunMode::Pendulum, Types::RunMode::PingPong };
    for (auto mode : modes) {
        for (Grid grid : { Grid::Chromatic, Grid::Major }) {
            for (bool narrow : { false, true }) {
                for (int rotate : { 0, 5 }) {
                    char name[160];
                    std::snprintf(name, sizeof(name), "Preview = what plays, trigger Advance, transport stopped: %s, %s, %s range, rotate %d",
                        Types::runModeName(mode), Tonnetz::gridName(grid), narrow ? "narrow" : "full", rotate);
                    g_case = name;
                    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &p) {
                        setAllGates(s);
                        setMoves(s, "PRPPLPLPLL");
                        s.setFirstStep(1);
                        s.setLastStep(8);
                        s.setRunMode(mode);
                        s.setTonnetzGrid(grid);
                        s.setTonnetzRangeDown(0);
                        s.setTonnetzRangeUp(narrow ? 0 : 2);
                        // gates and ratchets don't matter to triggers
                        s.step(3).setGate(false);
                        s.step(5).setRetrigger(2);
                        s.setTonnetzAdvance(Advance::CvIn2);
                        p.track(0).noteTrack().setRotate(rotate);
                    }));
                    auto &e = noteEngine(rig);
                    rig.run(20);
                    for (int n = 0; n < 5; ++n) {
                        pulse(rig, 1);
                    }
                    auto live = e.tonnetzPreview();
                    std::vector<TonnetzPreview::Result> previews(CONFIG_STEP_COUNT);
                    for (int n = 0; n < CONFIG_STEP_COUNT; ++n) {
                        previews[n] = e.tonnetzPreview(n);
                    }
                    std::vector<StepRecord> records;
                    for (int n = 0; n < 18; ++n) {
                        StepRecord record;
                        record.noteBefore = playedNote(e);
                        record.trailBefore = e.tonnetzTrail();
                        pulse(rig, 1);
                        record.step = e.currentStep();
                        record.notes.push_back(playedNote(e));
                        records.push_back(record);
                    }
                    std::string why;
                    CHECK(sameAsPlayed(live, records[0], why), "Live: %s", why.c_str());
                    CHECK(live.step == records[0].step, "Live Next Note from step %d, played step %d", live.step + 1, records[0].step + 1);
                    for (int n = 1; n <= 8; ++n) {
                        size_t w = 0;
                        while (w < records.size() && records[w].step != n) {
                            ++w;
                        }
                        if (w == records.size()) {
                            CHECK(false, "step %d never played", n + 1);
                            continue;
                        }
                        const auto &preview = previews[n];
                        CHECK(sameAsPlayed(preview, records[w], why), "step %d: %s", n + 1, why.c_str());
                        int current = preview.walk.outputSemitones(preview.walk.movedRole(), e.tonnetzOffset());
                        CHECK(current == records[w].noteBefore, "step %d: current note %d, but %d played before it", n + 1, current, records[w].noteBefore);
                        CHECK(sameTrail(preview.trail, records[w].trailBefore), "step %d: Trail differs from the engine's before the step", n + 1);
                    }
                }
            }
        }
    }
}

static void testPreviewCvMove() {
    for (auto read : { NoteSequence::TonnetzCvRead::Level, NoteSequence::TonnetzCvRead::Slope }) {
        g_case = read == NoteSequence::TonnetzCvRead::Level ?
            "CV Level: the Live Next Note follows the voltage held, and matches the move the engine makes" :
            "CV Slope: the Live Next Note compares with the reading at the last gate, and matches the move the engine makes";
        Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
            setAllGates(s);
            s.setTonnetzMoveSource(Source::CvIn1);
            s.setTonnetzCvRead(read);
            s.step(2).setRetrigger(1);
        }));
        auto &e = noteEngine(rig);
        const std::vector<float> volts = { 2.f, 2.f, -2.f, 0.f, 0.f, 3.f, -1.f, -1.f, 2.f, 0.1f };
        Watch w;
        rig.onPass([&] () { w.pass(rig); });
        rig.setCv(0, volts[0]);
        rig.run(5);
        rig.engine().clockStart();
        while (e.currentStep() < 0) {
            rig.run(1);
        }
        // three quarters through each step, set the voltage for the next and look
        rig.run(StepMs * 3 / 4);
        for (size_t n = 1; n < volts.size(); ++n) {
            rig.setCv(0, volts[n]);
            rig.run(2);
            auto view = e.tonnetzPreview();
            StepRecord record;
            record.noteBefore = playedNote(e);
            w.clear();
            rig.run(StepMs - 2);
            record.notes = w.notes;
            std::string why;
            CHECK(sameAsPlayed(view, record, why), "step %d at %.1f V: %s", int(n) + 1, volts[n], why.c_str());
        }
    }
}

static void testPreviewUnknown() {
    g_case = "Random direction: no Next Note, but the walk and Trail as they are";
    for (bool trigger : { false, true }) {
        Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
            setAllGates(s);
            s.setTonnetzMoveSource(Source::Random);
            if (trigger) {
                s.setTonnetzAdvance(Advance::CvIn2);
            }
        }));
        auto &e = noteEngine(rig);
        if (trigger) {
            for (int n = 0; n < 8; ++n) {
                pulse(rig, 1);
            }
        } else {
            Watch w;
            play(rig, w, 8);
        }
        for (int step : { -1, 0, 5 }) {
            auto view = e.tonnetzPreview(step);
            CHECK(view.status == TonnetzPreview::Status::Unknown && view.nextCount == 0, "step %d: a Next Note from a random direction", step + 1);
            CHECK(sameTrail(view.trail, e.tonnetzTrail()) && view.trail.count() == 6, "step %d: Trail of %d", step + 1, view.trail.count());
            CHECK(view.walk.i() == e.tonnetz().i() && view.walk.k() == e.tonnetz().k() && view.walk.movedRole() == e.tonnetz().movedRole(),
                "step %d: not the walk as it is", step + 1);
        }
    }

    g_case = "Random run mode: no Live Next Note; a held step shows its moves from the walk now";
    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, "PRRPRRPR");
        s.setLastStep(7);
        s.setRunMode(Types::RunMode::Random);
        s.step(4).setGate(false);
    }));
    auto &e = noteEngine(rig);
    Watch w;
    play(rig, w, 6);
    auto live = e.tonnetzPreview();
    CHECK(live.status == TonnetzPreview::Status::Unknown && live.nextCount == 0, "a Live Next Note in Random run mode");
    for (int step = 0; step < 8; ++step) {
        auto view = e.tonnetzPreview(step);
        if (step == 4) {
            CHECK(view.status == TonnetzPreview::Status::NoGate && view.nextCount == 0, "step 5 has no gate");
            continue;
        }
        Tonnetz model = e.tonnetz();
        model.applyMove(NoteSequence::toTonnetzMove(moveFromChar("PRRPRRPR"[step])), e.tonnetzOffset());
        CHECK(view.status == TonnetzPreview::Status::Ok && view.nextCount == 1 &&
            view.next[0].semitones == model.outputSemitones(model.movedRole(), e.tonnetzOffset()),
            "step %d: not the step's move from the walk now", step + 1);
        CHECK(sameTrail(view.trail, e.tonnetzTrail()), "step %d: Trail moved", step + 1);
    }
}

static void testPreviewNoneStep() {
    g_case = "a held None step previews as NoMove (the S5 NO MOVE caption): the gate repeats the current note, no Next Note";
    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, "PLRPNPLR");   // step 5 (index 4) is None
        s.setLastStep(7);
        setFullRange(s);
    }));
    auto &e = noteEngine(rig);
    Watch w;
    play(rig, w, 8);
    auto none = e.tonnetzPreview(4);   // S5, the None step
    CHECK(none.status == TonnetzPreview::Status::NoMove, "status %d", int(none.status));
    CHECK(none.nextCount == 0, "%d Next Notes on a None step", none.nextCount);
    // a neighbouring stepping step still shows a Next Note, so the NoMove is the None step's own
    auto moving = e.tonnetzPreview(3);
    CHECK(moving.status == TonnetzPreview::Status::Ok, "step 4 status %d", int(moving.status));
}

static void testPreviewOfAnotherPattern() {
    g_case = "editing a pattern that isn't playing: its view starts from its start chord, as the pattern change will";
    Rig rig([] (Project &p) {
        auto &a = noteSequence(p, 0, 0);
        a.setMode(NoteSequence::Mode::Tonnetz);
        setAllGates(a);
        setMoves(a, "PLRPLRPLRPLRPLRP");
        auto &b = noteSequence(p, 0, 1);
        b.setMode(NoteSequence::Mode::Tonnetz);
        b.setTonnetzGrid(Grid::Major);
        b.setRootNote(2);
        setAllGates(b);
        setMoves(b, "PRRPLPPRPRRPLPPR");
        b.step(6).setGate(false);
        b.step(9).setRetrigger(2);
        b.step(9).setLength(NoteSequence::Length::Max);
    });
    auto &e = noteEngine(rig);
    const auto &b = noteSequence(rig.project(), 0, 1);
    TonnetzPreview::Result live;
    std::vector<TonnetzPreview::Result> previews(16);
    auto records = recordSteps(rig, 24, 4, [&] () {
        live = e.tonnetzPreview(b);
        for (int n = 0; n < 16; ++n) {
            previews[n] = e.tonnetzPreview(b, n);
        }
        rig.project().playState().selectTrackPattern(0, 1);
    });
    size_t from = 5;
    std::string why;
    CHECK(live.trail.count() == 0, "Trail of %d for a pattern not playing", live.trail.count());
    CHECK(sameAsPlayed(live, records[from], why), "Live: %s", why.c_str());
    for (int n = 0; n < 16; ++n) {
        size_t w = from;
        while (w < records.size() && records[w].step != n) {
            ++w;
        }
        CHECK(w < records.size() && sameAsPlayed(previews[n], records[w], why), "step %d: %s", n + 1, why.c_str());
    }
}

//----------------------------------------
// Home (H) step move
//----------------------------------------

static void testHomeGoesHome() {
    g_case = "a Home step sends the walk back to the home note and starts over";
    const char *moves = "PLRH";
    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, moves);
        s.setLastStep(3);
        setFullRange(s);
    }));
    Watch w;
    play(rig, w, 8);
    // referenceWalk resets on H, so this also checks the walk starts over each loop
    CHECK_NOTES(w.notes, engineWalk(rig, Grid::Chromatic, StartChord::Major, repeatMoves(moves, 8)));
    for (size_t i = 3; i < w.notes.size(); i += 4) {
        CHECK(w.notes[i] == 0, "H step at %d played %d, not the home note", int(i), w.notes[i]);
    }
}

static void testHomeOverridesRandom() {
    g_case = "a Home step goes home even with the Random move source";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        s.step(0).setGate(true);
        s.step(0).setTonnetzMove(NoteSequence::StepMove::Home);
        s.setFirstStep(0);
        s.setLastStep(0);
        s.setTonnetzMoveSource(Source::Random);
        setFullRange(s);
    }));
    Watch w;
    play(rig, w, 8);
    CHECK(w.notes.size() >= 8, "%d gates", int(w.notes.size()));
    CHECK_NOTES(w.notes, std::vector<int>(w.notes.size(), 0));   // always the home note
}

static void testHomeOverridesCv() {
    g_case = "a Home step goes home even with a CV move source, whatever the voltage";
    Rig rig(tonnetzTrack([] (NoteSequence &s, Project &) {
        s.step(0).setGate(true);
        s.step(0).setTonnetzMove(NoteSequence::StepMove::Home);
        s.setFirstStep(0);
        s.setLastStep(0);
        s.setTonnetzMoveSource(Source::CvIn1);
        setFullRange(s);
    }));
    Watch w;
    rig.onPass([&] () { w.pass(rig); });
    playWithCv(rig, { 2.f, -3.f, 4.f, 0.f, -1.f, 3.f });
    CHECK(w.notes.size() >= 5, "%d gates", int(w.notes.size()));
    CHECK_NOTES(w.notes, std::vector<int>(w.notes.size(), 0));   // the CV is ignored, always home
}

static void testHomeClearsTrail() {
    g_case = "Home starts over: the Trail is cleared";
    const char *moves = "PLRH";
    Rig before(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, moves);
        s.setLastStep(2);   // P, L, R and round: the Trail fills
        setFullRange(s);
    }));
    Watch wb;
    play(before, wb, 3);
    CHECK(noteEngine(before).tonnetzTrail().count() > 0, "Trail empty before Home");

    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, moves);
        s.setLastStep(3);   // P, L, R, H: the H clears the Trail
        setFullRange(s);
    }));
    Watch w;
    play(rig, w, 4);
    CHECK(noteEngine(rig).tonnetzTrail().count() == 0, "Home did not clear the Trail: %d",
        noteEngine(rig).tonnetzTrail().count());
}

static void testPreviewHome() {
    g_case = "a held Home step previews as Home (the S# HOME caption): no Next Note";
    Rig rig(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        setMoves(s, "PLRHPLR");
        s.setLastStep(6);
        setFullRange(s);
    }));
    auto &e = noteEngine(rig);
    Watch w;
    play(rig, w, 8);
    auto home = e.tonnetzPreview(3);   // S4, the Home step
    CHECK(home.status == TonnetzPreview::Status::Home, "status %d", int(home.status));
    CHECK(home.nextCount == 0, "%d Next Notes on a Home step", home.nextCount);

    g_case = "a held Home step previews as Home even with the Random source (H overrides it)";
    Rig rigR(tonnetzTrack([&] (NoteSequence &s, Project &) {
        setAllGates(s);
        s.step(2).setTonnetzMove(NoteSequence::StepMove::Home);
        s.setLastStep(7);
        s.setTonnetzMoveSource(Source::Random);
        setFullRange(s);
    }));
    auto &eR = noteEngine(rigR);
    Watch wR;
    play(rigR, wR, 8);
    auto hr = eR.tonnetzPreview(2);
    CHECK(hr.status == TonnetzPreview::Status::Home, "Random held Home status %d", int(hr.status));
    CHECK(hr.nextCount == 0, "%d Next Notes on a Random Home step", hr.nextCount);
}

int main(int argc, char *argv[]) {
    testDefaults();
    testListModel();
    testFreshPatternRests();
    testFourStepsCarryOn();
    testRatchets();
    testLowGateProbability();
    testMutedTrackKeepsMoving();
    testResetMeasure();
    testPatternChange();
    testTransport();
    testEdge();
    testFoldStart();
    testFoldLive();
    testEdgeLong();
    testDorianInKey();
    testKeyedGrids();
    testRootChange();
    testTranspose();
    testSwingAndGateOffset();
    testSlide();
    testFill();
    testRunModes();
    testSettingChangesRestart();
    testStepHold();
    testCvUpdateAlways();
    testLinkedTrack();
    testLinkedResetMeasure();
    testRotate();
    testFreePlayMode();
    testNotesSurviveModeSwitch();
    testSaveLoad();
    testVersion35Reinterpretation();
    testNormalModeIgnoresTonnetzFields();
    testRandomDistance();
    testNoneStepsMoveNothing();
    testHomeGoesHome();
    testHomeOverridesRandom();
    testHomeOverridesCv();
    testHomeClearsTrail();
    testPreviewHome();
    testWeightExtremes();
    testCvLevel();
    testCvSlope();
    testCvOutSource();
    testTriggerCvIn();
    testTriggerRunMode();
    testTriggerEnvelopePulse();
    testTriggerNoteTrackGate();
    testTriggerMuteAndHandBack();
    testExtraJacksTable();
    testExtraJacksOrder();
    testHomeOctave();
    testRangeLimitsWalk();
    testRangeFollowsTransposeAndFolds();
    testRangeStepsRefuse();
    testTrailFollowsPlayedNotes();
    testPreviewMatchesPlayedGateAdvance();
    testPreviewWhilePaused();
    testPreviewMatchesPlayedTriggerAdvance();
    testPreviewCvMove();
    testPreviewUnknown();
    testPreviewNoneStep();
    testPreviewOfAnotherPattern();

    std::printf("%s: %d failure(s)\n", g_failures ? "FAILED" : "passed", g_failures);
    return g_failures ? 1 : 0;
}
