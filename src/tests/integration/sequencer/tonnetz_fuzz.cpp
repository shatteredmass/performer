// Tonnetz mode: randomized soak in the headless desktop simulator.
//
// Builds random projects (several Tonnetz and Normal note tracks, random step
// settings, grids, roots, octaves, swing, fills, links, run modes) and plays
// them for simulated minutes while throwing random live changes at them:
// transport, pattern changes, mutes, fills, root/octave/transpose, grid, start
// chord and mode switches, step edits and step holds.
//
// After every engine pass, each Tonnetz track is checked against a shadow walk
// made with Tonnetz.h from what the engine did: after a restart the walk must
// be the fresh start chord, and the moves of a step must use that step's
// direction with the edge check at the track's current offset. The chord,
// shape, last move, grid position and moved note must all match exactly.
// Every note heard on a gate rise must be one the walk produced, inside +-5 V.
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
};

struct Stats {
    uint64_t passes = 0;
    uint64_t moves = 0;
    uint64_t refused = 0;
    uint64_t restarts = 0;
    uint64_t rises = 0;
    uint64_t risesChecked = 0;
    uint64_t events = 0;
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
            int wait = int(pick(20, 1500));
            rig.run(wait);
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
            st.setTonnetzDirectionValue(int(pick(0, 2)) - 1);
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
        randomizeSteps(s);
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

        int kind = int(pick(0, 19));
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
                expectRestartAll("play");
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
                seq.step(int(pick(0, 15))).setTonnetzDirectionValue(int(pick(0, 2)) - 1);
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
        }
    }

    Tonnetz::Offset offsetFor(int t) {
        auto &p = _rig->project();
        auto &e = noteEngine(*_rig, t);
        const auto &track = p.track(t).noteTrack();
        int rootNote = e.sequence().selectedRootNote(p.rootNote());
        return Tonnetz::makeOffset(e.sequence().tonnetzGrid(), rootNote, track.octave(), track.transpose());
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
        return a.grid() == b.grid() && a.isMinor() == b.isMinor() && a.lastMove() == b.lastMove() &&
            a.i() == b.i() && a.k() == b.k() && a.movedRole() == b.movedRole() &&
            a.note(0) == b.note(0) && a.note(1) == b.note(1) && a.note(2) == b.note(2);
    }

    static void describe(const char *label, const Tonnetz &t) {
        std::printf("      %s grid %d minor %d last %d pos (%d,%d) moved %d notes %d %d %d\n", label,
            int(t.grid()), t.isMinor(), int(t.lastMove()), int(t.i()), int(t.k()), t.movedRole(), t.note(0), t.note(1), t.note(2));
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
            if (resetDivisor > 0 && running && _prevRunning && tick > _prevTick &&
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
                // a restart uses the active sequence's grid and start chord
                CHECK(e.tonnetz().grid() == seq.tonnetzGrid(), "seed %u track %d: restarted on grid %d, sequence grid %d", _seed, t, int(e.tonnetz().grid()), int(seq.tonnetzGrid()));
                sh.walk.reset(seq.tonnetzGrid(), seq.tonnetzStartChord());
                sh.restarts = restarts;
            }

            // the engine folds the chord back inside +-5 V at the start of every pass
            sh.walk.fold(offsetFor(t));

            uint32_t moves = e.tonnetzMoveCount();
            int n = int(moves - sh.moves);
            if (n > 0) {
                CHECK(seq.isTonnetz(), "seed %u track %d: %d moves in Normal mode", _seed, t, n);
                CHECK(n <= 4, "seed %u track %d: %d moves in one pass", _seed, t, n);
                auto dir = seq.step(e.currentStep()).tonnetzDirection();
                auto offset = offsetFor(t);
                for (int m = 0; m < n; ++m) {
                    bool moved = sh.walk.move(dir, offset);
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
                for (int role = 0; role < 3; ++role) {
                    int semitones = e.tonnetz().outputSemitones(role, offset);
                    CHECK(semitones >= -Tonnetz::EdgeSemitones && semitones <= Tonnetz::EdgeSemitones,
                        "seed %u track %d t=%u: chord note %d at %d semitones, past the edge", _seed, t, rig.now(), role, semitones);
                }
            }

            if (seq.isTonnetz() && !sameWalk(sh.walk, e.tonnetz())) {
                CHECK(false, "seed %u track %d t=%u: engine walk differs from the shadow walk", _seed, t, rig.now());
                describe("engine", e.tonnetz());
                describe("shadow", sh.walk);
                sh.walk = e.tonnetz();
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
    const char *_expectWhy[CONFIG_TRACK_COUNT] = {};
    uint32_t _prevTick = 0;
    bool _prevRunning = false;

    void expectRestart(int t, const char *why) {
        _expectRestart[t] = int64_t(noteEngine(*_rig, t).tonnetzRestartCount()) + 1;
        _expectWhy[t] = why;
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

    std::printf("seeds %d x %d min: %llu passes, %llu moves (%llu refused), %llu restarts, %llu gates (%llu checked), %llu events, %.1f s\n",
        seeds, minutes, (unsigned long long)g_stats.passes, (unsigned long long)g_stats.moves, (unsigned long long)g_stats.refused,
        (unsigned long long)g_stats.restarts, (unsigned long long)g_stats.rises, (unsigned long long)g_stats.risesChecked,
        (unsigned long long)g_stats.events, secs);
    std::printf("%s: %d failure(s)\n", g_failures ? "FAILED" : "passed", g_failures);
    return g_failures ? 1 : 0;
}
