// Tonnetz mode: randomized soak in the headless desktop simulator.
//
// Builds random projects (several Tonnetz and Normal note tracks, random step
// settings, grids, roots, octaves, swing, fills, links, run modes) and plays
// them for simulated minutes while throwing random live changes at them:
// transport, pattern changes, mutes, fills, root/octave/transpose, grid, start
// chord and mode switches, step edits and step holds, and the stage 3
// settings: moves from steps (None/P/L/R), weighted Random, and CV Level and
// Slope sources, with trigger Advance from CV inputs (which the fuzz toggles
// every few tens of ms) and other tracks' gates.
//
// After every engine pass, each Tonnetz track is checked against a shadow walk
// made with Tonnetz.h from what the engine did: after a restart the walk must
// be the fresh start chord, and the moves of a step must use that step's move
// (a None move makes no move at all) with the edge check at the track's
// current offset. The chord, shape, last move, grid position and moved note
// must all match exactly. Every note heard on a gate rise must be one the walk
// produced, inside +-5 V. Steps and CV input moves are followed exactly: Level
// is a function of the voltage alone, Slope of the voltage and the previous
// reading, and the fuzz sets the CV inputs itself. Random and CV Out are
// checked for move counts and then taken from the engine, since the engine
// reads a CV Out mid-pass. A walk advanced by triggers makes one gate's moves
// per rising edge - a None move opens the gate and repeats the note - its gate
// must follow a CV trigger, and it may only restart on Reset, a pattern or
// setting change.
//
//   tonnetz_fuzz                         20 seeds, 5 simulated minutes each
//   tonnetz_fuzz --seeds 100 --minutes 2
//   tonnetz_fuzz --seed 42 --minutes 30  one seed, long

#include "tonnetz_rig.h"

#include <deque>
#include <random>

struct Shadow {
    Tonnetz walk;
    uint32_t moves = 0;
    uint32_t restarts = 0;
    std::deque<float> produced;     // volts of the most recent moves
    uint32_t lastModeChangeMs = 0;
    uint32_t lastModeChangeTick = 0;   // engine tick: a stopped transport keeps old notes queued
    bool wasTonnetz = false;
    float prevCv = 0.f;             // the engine's reading at the previous CV gate (CV Read = Slope)
    bool prevCvKnown = true;        // false once a reading the fuzz cannot see may have replaced it
    NoteSequence::TonnetzMoveSource seenSource = NoteSequence::TonnetzMoveSource::Steps;
    NoteSequence::TonnetzCvRead seenCvRead = NoteSequence::TonnetzCvRead::Level;
    bool inexactSince = false;      // the walk followed Random or CV Out at lastInexactTick
    uint32_t lastInexactTick = 0;
};

struct Stats {
    uint64_t passes = 0;
    uint64_t moves = 0;
    uint64_t refused = 0;
    uint64_t restarts = 0;
    uint64_t rises = 0;
    uint64_t risesChecked = 0;
    uint64_t events = 0;
    uint64_t triggerChecks = 0;
};

static Stats g_stats;

class Fuzz {
public:
    Fuzz(uint32_t seed) : _rng(seed), _seed(seed) {}

    void run(int minutes) {
        Rig rig([this] (Project &p) { buildProject(p); });
        _rig = &rig;
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
            syncShadow(t, true);
            _lastGate[t] = false;
            _expectRestart[t] = -1;
        }
        rig.onPass([this] () { check(); });
        rig.engine().clockStart();

        uint32_t endMs = rig.now() + uint32_t(minutes) * 60000;
        while (rig.now() < endMs && g_failures < 20) {
            // CV inputs change every few tens of ms: triggers for Advance, values for directions
            for (int wait = int(pick(20, 1500)); wait > 0 && g_failures < 20; ) {
                int chunk = std::min(wait, int(pick(5, 80)));
                rig.run(chunk);
                wait -= chunk;
                if (chance(30)) {
                    int channel = int(pick(0, 3));
                    float volts = chance(15) ? 0.8f + 0.01f * pick(0, 40) :
                                  chance(50) ? 0.1f * pick(20, 50) : -0.1f * pick(0, 50);
                    rig.setCv(channel, volts);
                }
            }
            randomEvent();
        }
        _rig = nullptr;
    }

private:
    // random helpers
    uint32_t pick(uint32_t lo, uint32_t hi) { return lo + _rng() % (hi - lo + 1); }
    bool chance(int percent) { return int(_rng() % 100) < percent; }

    void randomizeSteps(NoteSequence &s) {
        for (int i = 0; i < CONFIG_STEP_COUNT; ++i) {
            auto &st = s.step(i);
            st.setGate(chance(70));
            st.setGateProbability(chance(80) ? NoteSequence::GateProbability::Max : int(pick(0, 7)));
            st.setGateOffset(chance(70) ? 0 : int(pick(0, NoteSequence::GateOffset::Max)));
            st.setSlide(chance(10));
            st.setRetrigger(chance(70) ? 0 : int(pick(0, 3)));
            st.setRetriggerProbability(chance(80) ? NoteSequence::RetriggerProbability::Max : int(pick(0, 7)));
            st.setLength(int(pick(0, 7)));
            st.setLengthVariationRange(chance(80) ? 0 : int(pick(0, 14)) - 7);
            st.setLengthVariationProbability(int(pick(0, 7)));
            st.setNote(int(pick(0, 48)) - 24);
            st.setCondition(chance(85) ? Types::Condition::Off : Types::Condition(pick(0, int(Types::Condition::Last) - 1)));
            // mostly None/P/L/R; Home now and then so the walk starts over but still moves plenty
            st.setTonnetzMoveValue(chance(10) ? int(NoteSequence::StepMove::Home) : int(pick(0, 3)));
        }
    }

    void randomizeSequence(NoteSequence &s) {
        static const int divisors[] = { 3, 6, 12, 12, 12, 24, 48 };
        s.setDivisor(divisors[pick(0, 6)]);
        s.setRunMode(Types::RunMode(pick(0, int(Types::RunMode::Last) - 1)));
        int first = int(pick(0, 15));
        s.setFirstStep(0);
        s.setLastStep(15);
        s.setLastStep(int(pick(first, 15)));
        s.setFirstStep(first);
        // stock bug: PingPong over a single step divides by zero in SequenceState
        // (traps on the desktop, returns 0 on the Cortex-M4); keep clear of it
        if (s.runMode() == Types::RunMode::PingPong && s.firstStep() == s.lastStep()) {
            s.setRunMode(Types::RunMode::Forward);
        }
        s.setResetMeasure(chance(70) ? 0 : int(pick(1, 4)));
        s.setRootNote(chance(40) ? -1 : int(pick(0, 11)));
        s.setMode(chance(75) ? NoteSequence::Mode::Tonnetz : NoteSequence::Mode::Normal);
        s.setTonnetzGrid(Grid(pick(0, int(Grid::Last) - 1)));
        s.setTonnetzStartChord(StartChord(pick(0, 1)));
        randomizeStage3(s);
        randomizeSteps(s);
    }

    void randomizeStage3(NoteSequence &s) {
        using Source = NoteSequence::TonnetzMoveSource;
        using Advance = NoteSequence::TonnetzAdvance;
        int r = int(pick(0, 99));
        s.setTonnetzMoveSource(r < 45 ? Source::Steps : r < 60 ? Source::Random :
                                    r < 85 ? Source(int(Source::CvIn1) + pick(0, 3)) : Source(int(Source::CvOut1) + pick(0, 7)));
        s.setTonnetzDistance(int(pick(1, NoteSequence::TonnetzDistanceMax)));
        s.setTonnetzCvRead(NoteSequence::TonnetzCvRead(pick(0, 1)));
        s.setTonnetzBuffer(int(pick(0, 31)));
        s.setTonnetzSplit(int(pick(0, uint32_t(2 * NoteSequence::TonnetzSplitMax))) - NoteSequence::TonnetzSplitMax);
        // weights include 0 (a move never picked) and 100 % (always picked) extremes
        s.setTonnetzWeightP(int(pick(0, uint32_t(NoteSequence::TonnetzWeightMax * 5))));
        s.setTonnetzWeightL(int(pick(0, uint32_t(NoteSequence::TonnetzWeightMax * 5))));
        s.setTonnetzWeightR(int(pick(0, uint32_t(NoteSequence::TonnetzWeightMax * 5))));
        r = int(pick(0, 99));
        auto advance = r < 65 ? Advance::Sequence : r < 85 ? Advance(int(Advance::CvIn1) + pick(0, 3)) : Advance(int(Advance::Track1) + pick(0, 7));
        // the UI never offers a track its own gate
        s.setTonnetzAdvance(s.isOwnTrack(advance) ? Advance::Sequence : advance);
        randomizeRange(s);
    }

    void randomizeRange(NoteSequence &s) {
        s.setTonnetzHomeOctave(chance(60) ? 4 : int(pick(-1, 8)));
        s.setTonnetzRangeDown(chance(50) ? 1 : int(pick(0, 9)));
        s.setTonnetzRangeUp(chance(50) ? 1 : int(pick(0, 9)));
    }

    void buildProject(Project &p) {
        p.setTempo(float(pick(60, 240)));
        p.setSwing(chance(50) ? 50 : int(pick(50, 75)));
        p.setRootNote(int(pick(0, 11)));
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
            auto &track = p.track(t).noteTrack();
            randomizeTrack(track);
            for (int pattern = 0; pattern < 4; ++pattern) {
                randomizeSequence(track.sequence(pattern));
            }
            if (t > 0 && chance(15)) {
                p.track(t).setLinkTrack(int(pick(0, t - 1)));
            }
            p.playState().trackState(t).setFillAmount(int(pick(0, 100)));
        }
    }

    void randomizeTrack(NoteTrack &track) {
        track.setPlayMode(chance(80) ? Types::PlayMode::Aligned : Types::PlayMode::Free);
        track.setFillMode(NoteTrack::FillMode(pick(0, int(NoteTrack::FillMode::Last) - 1)));
        track.setCvUpdateMode(NoteTrack::CvUpdateMode(pick(0, 1)));
        track.setSlideTime(chance(60) ? 0 : int(pick(0, 100)));
        // octaves up to the edge so refusals happen
        track.setOctave(chance(70) ? int(pick(0, 4)) - 2 : int(pick(0, 10)) - 5);
        track.setTranspose(chance(70) ? 0 : int(pick(0, 24)) - 12);
        track.setRotate(chance(80) ? 0 : int(pick(0, 8)) - 4);
        track.setGateProbabilityBias(chance(85) ? 0 : int(pick(0, 8)) - 4);
        track.setRetriggerProbabilityBias(chance(85) ? 0 : int(pick(0, 8)) - 4);
        track.setLengthBias(chance(85) ? 0 : int(pick(0, 8)) - 4);
    }

    void randomEvent() {
        auto &rig = *_rig;
        auto &p = rig.project();
        int t = int(pick(0, CONFIG_TRACK_COUNT - 1));
        auto &track = p.track(t).noteTrack();
        auto &seq = track.sequence(p.playState().trackState(t).pattern());
        ++g_stats.events;

        int kind = int(pick(0, 23));
        _log.push_back({ rig.now(), "kind " + std::to_string(kind) + " track " + std::to_string(t) });
        if (_log.size() > 12) {
            _log.pop_front();
        }

        switch (kind) {
        case 0:
            if (rig.engine().clockRunning()) {
                rig.engine().clockStop();
            } else if (chance(50)) {
                rig.engine().clockContinue();
            } else {
                rig.engine().clockStart();
                for (int i = 0; i < CONFIG_TRACK_COUNT; ++i) {
                    if (!triggered(i)) {
                        expectRestart(i, "play");
                    }
                }
            }
            break;
        case 1:
            if (chance(30)) {
                rig.engine().clockReset();
                expectRestartAll("reset");
            }
            break;
        case 2:
        case 3: {
            int pattern = int(pick(0, 3));
            if (pattern != p.playState().trackState(t).pattern()) {
                expectRestart(t, "pattern change");
            }
            p.playState().selectTrackPattern(t, pattern);
            break;
        }
        case 4:
            p.playState().toggleMuteTrack(t);
            break;
        case 5:
            p.playState().fillTrack(t, chance(50));
            break;
        case 6:
            seq.setRootNote(chance(30) ? -1 : int(pick(0, 11)));
            break;
        case 7:
            track.setOctave(int(pick(0, 10)) - 5);
            break;
        case 8:
            track.setTranspose(int(pick(0, 24)) - 12);
            break;
        case 9:
            if (!seq.isTonnetz()) {
                expectRestart(t, "switch into Tonnetz");
            }
            seq.setMode(seq.isTonnetz() ? NoteSequence::Mode::Normal : NoteSequence::Mode::Tonnetz);
            break;
        case 10: {
            auto grid = Grid(pick(0, int(Grid::Last) - 1));
            if (seq.isTonnetz() && grid != seq.tonnetzGrid()) {
                expectRestart(t, "grid change");
            }
            seq.setTonnetzGrid(grid);
            break;
        }
        case 11: {
            auto start = StartChord(pick(0, 1));
            if (seq.isTonnetz() && start != seq.tonnetzStartChord()) {
                expectRestart(t, "start chord change");
            }
            seq.setTonnetzStartChord(start);
            break;
        }
        case 12:
        case 13:
            for (int n = int(pick(1, 6)); n > 0; --n) {
                seq.step(int(pick(0, 15))).setTonnetzMoveValue(int(pick(0, 3)));
            }
            break;
        case 14:
            for (int n = int(pick(1, 6)); n > 0; --n) {
                auto &st = seq.step(int(pick(0, 15)));
                st.setGate(!st.gate());
                st.setRetrigger(int(pick(0, 3)));
            }
            break;
        case 15:
            if (!rig.engine().clockRunning()) {
                // hold a step for a while, then let go
                noteEngine(rig, t).setMonitorStep(int(pick(0, 15)));
                _monitoring[t] = true;
                rig.run(int(pick(5, 200)));
                noteEngine(rig, t).setMonitorStep(-1);
                rig.run(2);
                _monitoring[t] = false;
            }
            break;
        case 16:
            p.setTempo(float(pick(60, 240)));
            break;
        case 17:
            p.setSwing(int(pick(50, 75)));
            break;
        case 18:
            randomizeTrack(track);
            break;
        case 19:
            p.setRootNote(int(pick(0, 11)));
            break;
        case 23:
            randomizeRange(seq);
            break;
        case 22: {
            // give a higher CV jack to this track (its own jack stays first), or hand it back
            int channel = int(pick(0, CONFIG_CHANNEL_COUNT - 1));
            if (channel > t) {
                p.setCvOutputTrack(channel, chance(60) ? t : channel);
            }
            break;
        }
        case 20:
        case 21:
            // direction source, distance, CV read, zero zone, advance: none of these restart
            randomizeStage3(seq);
            break;
        }
    }

    Tonnetz::Offset offsetFor(int t) {
        auto &p = _rig->project();
        auto &e = noteEngine(*_rig, t);
        const auto &track = p.track(t).noteTrack();
        int rootNote = e.sequence().selectedRootNote(p.rootNote());
        const auto &seq = e.sequence();
        return Tonnetz::makeOffset(seq.tonnetzGrid(), rootNote, seq.tonnetzHomeOctave() - 4 + track.octave(), track.transpose(),
            seq.tonnetzRangeDown(), seq.tonnetzRangeUp());
    }

    void syncShadow(int t, bool fresh) {
        auto &e = noteEngine(*_rig, t);
        auto &sh = _shadow[t];
        if (fresh) {
            sh.walk.reset(e.sequence().tonnetzGrid(), e.sequence().tonnetzStartChord());
        }
        sh.moves = e.tonnetzMoveCount();
        sh.restarts = e.tonnetzRestartCount();
    }

    static bool sameWalk(const Tonnetz &a, const Tonnetz &b) {
        return a.grid() == b.grid() && a.isMinor() == b.isMinor() &&
            a.i() == b.i() && a.k() == b.k() && a.movedRole() == b.movedRole() &&
            a.note(0) == b.note(0) && a.note(1) == b.note(1) && a.note(2) == b.note(2);
    }

    static void describe(const char *label, const Tonnetz &t) {
        std::printf("      %s grid %d minor %d pos (%d,%d) moved %d notes %d %d %d\n", label,
            int(t.grid()), t.isMinor(), int(t.i()), int(t.k()), t.movedRole(), t.note(0), t.note(1), t.note(2));
    }

    void check() {
        auto &rig = *_rig;
        ++g_stats.passes;
        uint32_t tick = rig.engine().tick();
        bool running = rig.engine().clockRunning();
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
            auto &e = noteEngine(rig, t);
            auto &sh = _shadow[t];
            const auto &seq = e.sequence();

            // reset measure: a restart at every multiple of the measure the clock ran through;
            // a linked track restarts with the leader at the head of its chain
            int leader = t;
            while (rig.project().track(leader).linkTrack() >= 0) {
                leader = rig.project().track(leader).linkTrack();
            }
            uint32_t resetDivisor = noteEngine(rig, leader).sequence().resetMeasure() * rig.engine().measureDivisor();
            if (!triggered(t) && resetDivisor > 0 && running && _prevRunning && tick > _prevTick &&
                tick / resetDivisor != _prevTick / resetDivisor) {
                expectRestart(t, "reset measure");
                _expectRestart[t] = sh.restarts + 1;
            }

            if (_expectRestart[t] >= 0) {
                CHECK(int64_t(e.tonnetzRestartCount()) >= _expectRestart[t], "seed %u track %d t=%u: no restart after %s",
                    _seed, t, rig.now(), _expectWhy[t]);
                _expectRestart[t] = -1;
            }

            if (seq.isTonnetz() != sh.wasTonnetz) {
                sh.wasTonnetz = seq.isTonnetz();
                sh.lastModeChangeMs = rig.now();
                sh.lastModeChangeTick = rig.engine().tick();
            }

            uint32_t restarts = e.tonnetzRestartCount();
            if (restarts != sh.restarts) {
                g_stats.restarts += restarts - sh.restarts;
                // a walk advanced by triggers ignores Play and Reset Measure
                CHECK(!triggered(t) || _allowRestart[t], "seed %u track %d t=%u: triggered walk restarted with no Reset, pattern or setting change",
                    _seed, t, rig.now());
                // a restart uses the active sequence's grid and start chord
                CHECK(e.tonnetz().grid() == seq.tonnetzGrid(), "seed %u track %d: restarted on grid %d, sequence grid %d", _seed, t, int(e.tonnetz().grid()), int(seq.tonnetzGrid()));
                sh.walk.reset(seq.tonnetzGrid(), seq.tonnetzStartChord());
                sh.prevCv = 0.f;
                sh.prevCvKnown = true;
                sh.restarts = restarts;
            }
            _allowRestart[t] = false;

            // the engine folds the chord back inside +-5 V at the start of every pass
            sh.walk.fold(offsetFor(t));

            if (seq.isTonnetz()) {
                // a move source or CV read change may leave the engine's previous reading holding
                // a value the shadow cannot follow; resync on the next Slope gate
                auto source = seq.tonnetzMoveSource();
                auto cvRead = seq.tonnetzCvRead();
                if (source != sh.seenSource || cvRead != sh.seenCvRead) {
                    sh.seenSource = source;
                    sh.seenCvRead = cvRead;
                    sh.prevCvKnown = false;
                }
            }

            uint32_t moves = e.tonnetzMoveCount();
            int n = int(moves - sh.moves);
            const int movesThisPass = n;
            if (n > 0) {
                using Source = NoteSequence::TonnetzMoveSource;
                CHECK(seq.isTonnetz(), "seed %u track %d: %d moves in Normal mode", _seed, t, n);
                auto source = seq.tonnetzMoveSource();
                // one gate per pass: up to 4 ratchet hits from the sequence, one rising edge from a trigger
                int perGate = source == Source::Random ? seq.tonnetzDistance() : 1;
                CHECK(n <= (triggered(t) ? 1 : 4) * perGate, "seed %u track %d: %d moves in one pass (%s, %d per gate)",
                    _seed, t, n, triggered(t) ? "trigger" : "sequence", perGate);
                auto offset = offsetFor(t);
                bool exact = source != Source::Random && source < Source::CvOut1;
                // a Home step overrides every source, wherever the engine reads the steps: always
                // under Sequence advance, and under trigger advance only when the source is Steps
                bool readsSteps = source == Source::Steps || !triggered(t);
                bool stepHome = readsSteps && seq.step(e.currentStep()).tonnetzMove() == StepMove::Home;
                StepMove dir = StepMove::None;
                if (stepHome) {
                    // Home does not read or commit the CV, so sh.prevCv is left untouched
                    dir = StepMove::Home;
                } else if (source == Source::Steps) {
                    dir = seq.step(e.currentStep()).tonnetzMove();
                } else if (exact) {
                    // a CV input: the fuzz sets it, and it holds for the whole pass, so exact
                    float v = rig.engine().cvInput().channel(int(source) - int(Source::CvIn1));
                    if (seq.tonnetzCvRead() == NoteSequence::TonnetzCvRead::Level) {
                        // four zones: above +buffer the positive side (R the most positive end),
                        // below -buffer the negative side (P the most negative), inside the
                        // buffer the walk rests; when |split| <= buffer the L region collapses.
                        // Comparisons are strict, so exactly +-buffer is None.
                        float buffer = seq.tonnetzBufferVolts();
                        float split = seq.tonnetzSplitVolts();
                        dir = v > buffer ? (split > buffer ? (v > split ? StepMove::R : StepMove::L) : StepMove::R)
                            : v < -buffer ? (split < -buffer ? (v < split ? StepMove::P : StepMove::L) : StepMove::P)
                            : StepMove::None;
                    } else if (sh.prevCvKnown) {
                        // Slope: rising since the previous reading is P, falling is R, equal is None
                        dir = v > sh.prevCv ? StepMove::P : v < sh.prevCv ? StepMove::R : StepMove::None;
                    } else {
                        // the engine's previous reading was a CV Out voltage the fuzz cannot see:
                        // find the move that gives the engine's walk
                        bool found = false;
                        for (StepMove d : { StepMove::P, StepMove::L, StepMove::R }) {
                            Tonnetz copy = sh.walk;
                            for (int m = 0; m < n; ++m) {
                                copy.applyMove(NoteSequence::toTonnetzMove(d), offset);
                                copy.fold(offset);
                            }
                            if (!found && sameWalk(copy, e.tonnetz())) {
                                dir = d;
                                found = true;
                            }
                        }
                        CHECK(found, "seed %u track %d t=%u: no move gives the engine's walk", _seed, t, rig.now());
                    }
                    sh.prevCv = v;
                    sh.prevCvKnown = true;
                } else {
                    // Random, or a CV Out read mid-pass: take the engine's walk, which is checked for
                    // range here and for shape by the unit tests; notes heard are not checked for a while
                    sh.walk = e.tonnetz();
                    if (source >= Source::CvOut1) {
                        // the engine's previous reading is now a CV Out voltage the fuzz cannot see
                        sh.prevCvKnown = false;
                    }
                    sh.lastInexactTick = rig.engine().tick();
                    sh.inexactSince = true;
                    n = 0;
                    float volts = sh.walk.outputSemitones(sh.walk.movedRole(), offset) / 12.f;
                    CHECK(volts >= -5.f - 1e-6f && volts <= 5.f + 1e-6f, "seed %u track %d: note at %f V, past the edge", _seed, t, volts);
                    sh.produced.push_back(volts);
                    if (sh.produced.size() > 32) {
                        sh.produced.pop_front();
                    }
                    g_stats.moves += moves - sh.moves;
                }
                // a None move makes no move, so a pass with moves always has a move to make
                CHECK(n == 0 || dir != StepMove::None, "seed %u track %d: %d moves with no move planned", _seed, t, n);
                for (int m = 0; m < n; ++m) {
                    bool moved = true;
                    if (dir == StepMove::Home) {
                        // Home starts over: the engine resets the walk to the home chord and folds
                        sh.walk.reset(seq.tonnetzGrid(), seq.tonnetzStartChord());
                    } else {
                        moved = sh.walk.applyMove(NoteSequence::toTonnetzMove(dir), offset);
                    }
                    // the engine folds after each step's moves (one move for these sources)
                    sh.walk.fold(offset);
                    g_stats.refused += moved ? 0 : 1;
                    float volts = sh.walk.outputSemitones(sh.walk.movedRole(), offset) / 12.f;
                    // made or refused, the note is inside +-5 V: the chord is folded into range
                    CHECK(volts >= -5.f - 1e-6f && volts <= 5.f + 1e-6f, "seed %u track %d: %s note at %f V, past the edge", _seed, t, moved ? "moved" : "repeated", volts);
                    sh.produced.push_back(volts);
                    if (sh.produced.size() > 32) {
                        sh.produced.pop_front();
                    }
                }
                g_stats.moves += n;
                sh.moves = moves;
            } else if (n < 0) {
                CHECK(false, "seed %u track %d: move count went back", _seed, t);
                sh.moves = moves;
            }

            if (seq.isTonnetz()) {
                auto offset = offsetFor(t);
                // a gate that fires on a None move plays the walk's current note (it repeats), and
                // a fold or a restart can change that note without a move being pushed above; keep
                // it available for the heard check, deduplicated against the last entry
                float current = sh.walk.outputSemitones(sh.walk.movedRole(), offset) / 12.f;
                if (sh.produced.empty() || std::fabs(sh.produced.back() - current) > 1e-5f) {
                    sh.produced.push_back(current);
                    if (sh.produced.size() > 32) {
                        sh.produced.pop_front();
                    }
                }
                for (int role = 0; role < 3; ++role) {
                    int semitones = e.tonnetz().outputSemitones(role, offset);
                    CHECK(semitones >= -Tonnetz::EdgeSemitones && semitones <= Tonnetz::EdgeSemitones,
                        "seed %u track %d t=%u: chord note %d at %d semitones, past the edge", _seed, t, rig.now(), role, semitones);
                    // a range of two octaves or more always holds the whole chord
                    if (offset.high - offset.low >= 24) {
                        CHECK(semitones >= offset.low && semitones <= offset.high,
                            "seed %u track %d t=%u: chord note %d at %d semitones, outside the range %d to %d",
                            _seed, t, rig.now(), role, semitones, offset.low, offset.high);
                    }
                }
            }

            // the extra jacks (1 and 2: the fuzz keeps each track's own jack first) stay inside +-5 V;
            // the moved note's jack may still hold a Normal mode note, which may be anything
            if (seq.isTonnetz()) {
                for (int index = 1; index <= 2; ++index) {
                    float v = e.cvOutput(index);
                    CHECK(v >= -5.f - 1e-6f && v <= 5.f + 1e-6f, "seed %u track %d: jack %d at %f V", _seed, t, index, v);
                }
            }

            if (seq.isTonnetz() && !sameWalk(sh.walk, e.tonnetz())) {
                CHECK(false, "seed %u track %d t=%u: engine walk differs from the shadow walk", _seed, t, rig.now());
                describe("engine", e.tonnetz());
                describe("shadow", sh.walk);
                {
                    auto o = offsetFor(t);
                    std::printf("      offset semitones %d steps %d low %d high %d (home %d down %d up %d octave %d)\n", o.semitones, o.steps, o.low, o.high,
                        seq.tonnetzHomeOctave(), seq.tonnetzRangeDown(), seq.tonnetzRangeUp(), rig.project().track(t).noteTrack().octave());
                }
                std::printf("      source %d advance %d cvRead %d step %d moves this pass %d link %d running %d run mode %d\n",
                    int(seq.tonnetzMoveSource()), int(seq.tonnetzAdvance()), int(seq.tonnetzCvRead()), e.currentStep(),
                    movesThisPass, rig.project().track(t).linkTrack(), rig.engine().clockRunning(), int(seq.runMode()));
                for (const auto &ev : _log) {
                    std::printf("      event t=%u %s\n", ev.first, ev.second.c_str());
                }
                sh.walk = e.tonnetz();
            }

            // a CV trigger's gate opens on a rising edge and closes when the input falls
            // below 0.9 V; an input that was already high when chosen opens nothing. A None
            // move opens the gate too: the walk rests and the current note repeats (the walk
            // comparison above checks the move).
            if (triggered(t) && seq.tonnetzAdvance() <= NoteSequence::TonnetzAdvance::CvIn4 && !_monitoring[t]) {
                float v = rig.engine().cvInput().channel(int(seq.tonnetzAdvance()) - int(NoteSequence::TonnetzAdvance::CvIn1));
                // activity is the gate before mute: unmuting during a held trigger may open the output
                bool active = e.activity();
                CHECK(!active || v > 0.9f, "seed %u track %d t=%u: gate high with the trigger input at %f V", _seed, t, rig.now(), v);
                ++g_stats.triggerChecks;
            }

            // notes heard
            bool gate = e.gateOutput(0);
            if (gate && !_lastGate[t]) {
                ++g_stats.rises;
                // stock behaviour, Normal mode too: a muted track plays fill gates but keeps its old CV
                bool muted = rig.project().playState().trackState(t).mute();
                // notes queued in Normal mode can wait out a stopped transport: settle on engine ticks
                // (two bars), or a tick count that went back (Start and Reset clear the queues)
                uint32_t tick = rig.engine().tick();
                bool modeSettled = tick < sh.lastModeChangeTick || tick - sh.lastModeChangeTick > 2 * 4 * CONFIG_PPQN;
                // after Random or CV Out moves, ratchet notes the fuzz cannot know may still be queued
                bool exactSettled = !sh.inexactSince || tick < sh.lastInexactTick || tick - sh.lastInexactTick > 2 * 4 * CONFIG_PPQN;
                modeSettled = modeSettled && exactSettled;
                bool settled = seq.isTonnetz() && !muted && modeSettled && !_monitoring[t] &&
                    e.sequence().isTonnetz() && rig.project().track(t).noteTrack().slideTime() == 0 && !sh.produced.empty();
                if (settled) {
                    ++g_stats.risesChecked;
                    float cv = e.cvOutput(0);
                    bool found = false;
                    for (float v : sh.produced) {
                        found |= std::fabs(v - cv) < 1e-5f;
                    }
                    const auto &ts = rig.project().playState().trackState(t);
                    CHECK(found, "seed %u track %d t=%u: heard %f V, not a recent move (mute %d fill %d cvUpdate %d)", _seed, t, rig.now(), cv,
                        ts.mute(), ts.fill(), int(rig.project().track(t).noteTrack().cvUpdateMode()));
                    if (!found) {
                        std::printf("      produced:");
                        for (float v : sh.produced) {
                            std::printf(" %.3f", v);
                        }
                        std::printf("\n      pattern %d mode %d link %d lastModeChange %u step %d moves %u restarts %u running %d\n",
                            ts.pattern(), int(seq.mode()), rig.project().track(t).linkTrack(), sh.lastModeChangeMs, e.currentStep(),
                            e.tonnetzMoveCount(), e.tonnetzRestartCount(), rig.engine().clockRunning());
                        for (const auto &ev : _log) {
                            std::printf("      event t=%u %s\n", ev.first, ev.second.c_str());
                        }
                    }
                }
            }
            _lastGate[t] = gate;
        }
        _prevTick = tick;
        _prevRunning = running;
    }

    std::mt19937 _rng;
    uint32_t _seed;
    Rig *_rig = nullptr;
    Shadow _shadow[CONFIG_TRACK_COUNT];
    bool _lastGate[CONFIG_TRACK_COUNT] = {};
    bool _monitoring[CONFIG_TRACK_COUNT] = {};
    std::deque<std::pair<uint32_t, std::string>> _log;
    // restarts the fuzz predicts from what it did: checked on the next pass
    int64_t _expectRestart[CONFIG_TRACK_COUNT];
    bool _allowRestart[CONFIG_TRACK_COUNT] = {};
    const char *_expectWhy[CONFIG_TRACK_COUNT] = {};
    uint32_t _prevTick = 0;
    bool _prevRunning = false;

    void expectRestart(int t, const char *why) {
        _expectRestart[t] = int64_t(noteEngine(*_rig, t).tonnetzRestartCount()) + 1;
        _expectWhy[t] = why;
        _allowRestart[t] = true;
    }

    bool triggered(int t) {
        const auto &seq = noteEngine(*_rig, t).sequence();
        return seq.isTonnetz() && seq.tonnetzAdvance() != NoteSequence::TonnetzAdvance::Sequence;
    }
    void expectRestartAll(const char *why) {
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
            expectRestart(t, why);
        }
    }
};

int main(int argc, char *argv[]) {
    int seeds = 20;
    int minutes = 5;
    int firstSeed = 1;
    bool single = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--seeds" && i + 1 < argc) seeds = std::atoi(argv[++i]);
        else if (arg == "--minutes" && i + 1 < argc) minutes = std::atoi(argv[++i]);
        else if (arg == "--seed" && i + 1 < argc) { firstSeed = std::atoi(argv[++i]); single = true; }
        else if (arg == "--first" && i + 1 < argc) firstSeed = std::atoi(argv[++i]);
    }
    if (single) {
        seeds = 1;
    }

    auto start = std::chrono::steady_clock::now();
    for (int s = 0; s < seeds && g_failures < 20; ++s) {
        uint32_t seed = uint32_t(firstSeed + s);
        g_case = "fuzz";
        Fuzz(seed).run(minutes);
    }
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

    std::printf("seeds %d x %d min: %llu passes, %llu moves (%llu refused), %llu restarts, %llu gates (%llu checked), %llu events, %llu trigger gate checks, %.1f s\n",
        seeds, minutes, (unsigned long long)g_stats.passes, (unsigned long long)g_stats.moves, (unsigned long long)g_stats.refused,
        (unsigned long long)g_stats.restarts, (unsigned long long)g_stats.rises, (unsigned long long)g_stats.risesChecked,
        (unsigned long long)g_stats.events, (unsigned long long)g_stats.triggerChecks, secs);
    std::printf("%s: %d failure(s)\n", g_failures ? "FAILED" : "passed", g_failures);
    return g_failures ? 1 : 0;
}
