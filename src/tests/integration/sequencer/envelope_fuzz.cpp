// Envelope Track fuzz soak in the desktop simulator.
//
// Each seed builds a random patch (8 tracks, sometimes with stock tracks mixed in, random output
// layout, random CV routes into Time Scale and Event Bias), drives the CV inputs with random walks,
// and disrupts the patch while it runs:
//
//   Reset, Play, pattern changes, mutes, button triggers, edits to playing Envelopes,
//   Time Scale / Event Bias changes, engine suspend (as during file operations),
//   saving and reloading the project mid-run, switching tracks between Envelope and Note.
//
// A quarter of the seeds start just before the 32-bit millisecond counter wraps (49.7 days uptime).
//
// After every engine pass it checks:
//
//   CV jacks    finite (a NaN would reach the DAC as +5 V); within -5..+5 V; within the Level
//               Range the track was ever given; DAC code = calibrated code for that voltage
//   gate jacks  low when muted; Busy = Run in progress; Top = in the Top Segment
//   Runs        no doubled Runs, no stuck Runs (a Run never outlives the Segments it has begun);
//               each Run lasts exactly its declared length on the simulator's clock (longer
//               only if the engine was suspended during it, never shorter); a Run begins in the
//               pass that starts it, or, if an Event started it in the catch-up pass after a
//               suspend, at that Event's time
//   files       every project saved mid-run reloads and re-saves byte for byte
//
//   envelope_fuzz                              100 seeds x 10 simulated minutes
//   envelope_fuzz --seeds 1000 --minutes 60    a long run
//   envelope_fuzz --first 4711 --seeds 1       reproduce one seed

#include "envelope_rig.h"

#include <algorithm>
#include <random>

static constexpr float Eps = 1e-3f;

struct Stats {
    float minVolts = 100.f;
    float maxVolts = -100.f;
    float maxStep = 0.f;
    uint64_t passes = 0;
    uint64_t runs = 0;
    uint64_t resets = 0;
    uint64_t edits = 0;
    uint64_t suspends = 0;
    uint64_t reloads = 0;
    uint64_t modeSwitches = 0;
    uint64_t wrapSeeds = 0;
    uint64_t routedSeeds = 0;
};

class Fuzzer {
public:
    Fuzzer(uint32_t seed) : _rng(seed) {}

    int uniform(int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(_rng); }
    bool chance(float p) { return std::uniform_real_distribution<float>(0.f, 1.f)(_rng) < p; }
    float real(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(_rng); }
    float normal(float sigma) { return std::normal_distribution<float>(0.f, sigma)(_rng); }

    int lengthIndex() {
        // mostly 1 ms .. ~8 s, sometimes up to ~2.5 min
        return chance(0.85f) ? uniform(0, 620) : uniform(620, 800);
    }

    void randomSegment(EnvelopeTrack::Segment &segment, bool isTop) {
        if (chance(0.25f)) {
            segment.setSource(uniform(1, 4));
            segment.setMinIndex(uniform(0, 500));
            segment.setMaxIndex(uniform(0, 700)); // min > max allowed: inverts the mapping
        } else {
            segment.setSource(0);
            if (isTop && chance(0.3f)) {
                segment.setFixedIndex(EnvelopeTrack::ZeroLengthIndex, true);
            } else {
                segment.setFixedIndex(lengthIndex());
            }
        }
    }

    void randomLevels(EnvelopeTrack::Envelope &e) {
        int low, high;
        int kind = uniform(0, 19);
        if (kind == 0) {
            low = -5000; high = 5000;               // full range
        } else if (kind == 1) {
            low = high = uniform(-5000, 5000);      // flat: low == high
        } else if (kind == 2) {
            low = 5000; high = 5000;                // pinned at the top rail
        } else if (kind == 3) {
            low = -5000; high = -5000;              // pinned at the bottom rail
        } else {
            low = uniform(-5000, 5000);
            high = uniform(low, 5000);
        }
        e.setLevelLow(low);
        e.setLevelHigh(high);
    }

    void randomEvents(EnvelopeTrack::Envelope &e) {
        for (int ev = 0; ev < EnvelopeTrack::EventCount; ++ev) {
            e.setChance(Event(ev), chance(0.3f) ? 0 : uniform(0, EnvelopeTrack::ChanceMax));
            uint8_t targets = 0;
            int n = uniform(0, 3);
            for (int i = 0; i < n; ++i) {
                targets |= 1 << uniform(0, CONFIG_TRACK_COUNT - 1); // may hit stock tracks too
            }
            e.setTargets(Event(ev), targets);
        }
    }

    void randomEnvelope(EnvelopeTrack::Envelope &e) {
        randomSegment(e.rise(), false);
        randomSegment(e.top(), true);
        randomSegment(e.fall(), false);
        e.setRiseResponse(EnvelopeTrack::Response(uniform(0, 2)));
        e.setFallResponse(EnvelopeTrack::Response(uniform(0, 2)));
        randomLevels(e);
        randomEvents(e);
    }

    void randomTrack(EnvelopeTrack &track) {
        for (int pattern = 0; pattern < 2; ++pattern) {
            auto &seq = track.sequence(pattern);
            seq.setEnvelopeCount(uniform(1, 4));
            seq.setPlayOrder(EnvelopeTrack::PlayOrder(uniform(0, 1)));
            for (int i = 0; i < EnvelopeTrack::MaxEnvelopes; ++i) {
                randomEnvelope(seq.envelope(i));
            }
        }
        track.setGateMode(EnvelopeTrack::GateMode(uniform(0, 2)));
        track.setPulseEvents(uniform(0, EnvelopeTrack::AllPulseEvents));
        track.setTimeScaleIndex(chance(0.5f) ? 50 : uniform(0, 100));
        track.setEventBias(chance(0.5f) ? 0 : uniform(-50, 50));
        if (chance(0.3f)) {
            // CV In 1-4 or another track's gate (its own track becomes None)
            track.setTriggerInput(EnvelopeTrack::TriggerInput(uniform(1, int(EnvelopeTrack::TriggerInput::Last) - 1)));
            track.setTriggerThreshold(uniform(-3000, 3000));
        }
        track.setAutoStart(chance(0.4f));
    }

private:
    std::mt19937 _rng;
};

// Level band per track: the union of every low/high it was ever given (patterns 1 and 2 only;
// the fuzzer never selects other patterns)
struct Bands {
    float low[CONFIG_TRACK_COUNT];
    float high[CONFIG_TRACK_COUNT];

    void reset(int t) { low[t] = 100.f; high[t] = -100.f; }
    void widen(int t, const EnvelopeTrack::Envelope &e) {
        low[t] = std::min(low[t], e.levelLow() * 0.001f);
        high[t] = std::max(high[t], e.levelHigh() * 0.001f);
    }
    void widen(int t, const EnvelopeTrack &track) {
        for (int pattern = 0; pattern < 2; ++pattern) {
            for (int i = 0; i < EnvelopeTrack::MaxEnvelopes; ++i) {
                widen(t, track.sequence(pattern).envelope(i));
            }
        }
    }
};

static bool isEnvelope(Rig &rig, int t) {
    return rig.project().track(t).trackMode() == Track::TrackMode::Envelope;
}

static bool fuzzSeed(uint32_t seed, uint32_t minutes, Stats &total) {
    Fuzzer fz(seed);
    Bands bands;
    uint32_t passes = minutes * 60000;

    g_case = "fuzz";
    int failuresBefore = g_failures;

    bool mixedStock = fz.chance(0.25f);
    bool wrap = fz.chance(0.25f);
    uint32_t startTick = wrap ? uint32_t(0xffffffffu - fz.uniform(0, int(passes) - 1)) : 0;
    total.wrapSeeds += wrap;

    Rig rig([&] (Project &p) {
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
            bands.reset(t);
            if (mixedStock && t >= 6) {
                p.setTrackMode(t, t == 6 ? Track::TrackMode::Note : Track::TrackMode::Curve);
                continue;
            }
            p.setTrackMode(t, Track::TrackMode::Envelope);
            fz.randomTrack(p.track(t).envelopeTrack());
            bands.widen(t, p.track(t).envelopeTrack());
        }
        p.track(0).envelopeTrack().setAutoStart(true);

        // random output layout: a jack can show any track, several jacks the same track
        if (fz.chance(0.3f)) {
            for (int ch = 0; ch < CONFIG_CHANNEL_COUNT; ++ch) {
                p.setCvOutputTrack(ch, fz.uniform(0, CONFIG_TRACK_COUNT - 1));
                p.setGateOutputTrack(ch, fz.uniform(0, CONFIG_TRACK_COUNT - 1));
            }
        }

        // CV routes into Time Scale and Event Bias
        if (fz.chance(0.5f)) {
            int routes = fz.uniform(1, 2);
            for (int i = 0; i < routes; ++i) {
                auto &route = p.routing().route(i);
                route.setTarget(fz.chance(0.5f) ? Routing::Target::TimeScale : Routing::Target::EventBias);
                route.setTracks(uint8_t(fz.uniform(1, 255)));
                route.setSource(Routing::Source(int(Routing::Source::CvIn1) + fz.uniform(0, 3)));
                float a = fz.real(0.f, 1.f), b = fz.real(0.f, 1.f);
                route.setMin(std::min(a, b));
                route.setMax(std::max(a, b));
            }
        }
    }, startTick);
    total.routedSeeds += rig.project().routing().route(0).active();

    for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
        if (isEnvelope(rig, t)) {
            rig.env(t).setRng(seed * 0x9E3779B1u + t);
        }
    }

    float cvIn[4];
    for (int c = 0; c < 4; ++c) {
        cvIn[c] = fz.real(-5.f, 5.f);
    }
    float prev[CONFIG_CHANNEL_COUNT];
    for (int ch = 0; ch < CONFIG_CHANNEL_COUNT; ++ch) {
        prev[ch] = rig.engine().cvOutput().channel(ch);
    }
    uint32_t killed[CONFIG_TRACK_COUNT] = {};
    // independent Run timing, measured on the simulator's clock
    uint32_t seenStarted[CONFIG_TRACK_COUNT] = {};
    uint32_t seenEnded[CONFIG_TRACK_COUNT] = {};
    uint32_t runStartTick[CONFIG_TRACK_COUNT] = {};
    bool suspendedInRun[CONFIG_TRACK_COUNT] = {};
    uint64_t retiredRuns = 0;
    int suspendLeft = 0;
    uint32_t suspendTick = 0;
    // while checking the catch-up pass after resume: how long the engine was suspended
    uint32_t catchUpMs = 0;
    const auto &calibration = rig.model().settings().calibration();

    // Auto Start may already have begun a Run in the rig's first pass
    for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
        if (isEnvelope(rig, t)) {
            seenStarted[t] = rig.env(t).runsStarted();
            seenEnded[t] = rig.env(t).endsFired();
            runStartTick[t] = rig.now() - 1;
        }
    }

    auto forgetTrack = [&] (int t) {
        seenStarted[t] = seenEnded[t] = 0;
        killed[t] = 0;
        suspendedInRun[t] = false;
    };

    auto countKilled = [&] () {
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
            if (isEnvelope(rig, t)) {
                killed[t] += rig.env(t).runActive() ? 1 : 0;
            }
        }
    };

    // Run invariants (a Reset or reload ends a Run without End). Called after every engine pass
    // and right after any engine call made from inside a pass (resume, unlock), so Run starts and
    // Ends are timestamped with the tick they happened in.
    uint32_t pass = 0;
    auto checkRuns = [&] () {
        uint32_t tick = rig.now(); // inside a pass, the simulator's tick is the pass's own
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
            if (!isEnvelope(rig, t)) {
                continue;
            }
            auto &e = rig.env(t);
            CHECK(e.runsStarted() - e.endsFired() - killed[t] == (e.runActive() ? 1u : 0u),
                "seed %u track %d pass %u: started %u ended %u reset %u active %d",
                seed, t + 1, pass, e.runsStarted(), e.endsFired(), killed[t], e.runActive());
            // a Run lasts exactly its declared length: never shorter, and longer only if the
            // engine was suspended during it (it then catches up in the first pass back)
            if (e.endsFired() != seenEnded[t]) {
                // the catch-up pass after a suspend can play several short Runs that fit in the gap
                uint32_t ends = e.endsFired() - seenEnded[t];
                CHECK(ends == 1 || catchUpMs > 0, "seed %u track %d pass %u: %u Ends in one pass", seed, t + 1, pass, ends);
                if (ends == 1) {
                    uint32_t actual = tick - runStartTick[t];
                    uint32_t declared = e.lastRunDeclaredMs();
                    CHECK(actual >= declared, "seed %u track %d pass %u: Run ended early: %u ms of %u", seed, t + 1, pass, actual, declared);
                    CHECK(suspendedInRun[t] || actual == declared, "seed %u track %d pass %u: Run took %u ms, declared %u", seed, t + 1, pass, actual, declared);
                }
                seenEnded[t] = e.endsFired();
            }
            if (e.runsStarted() != seenStarted[t]) {
                // a Run that an Event started in a late (catch-up) pass begins at the Event's
                // time, so chains don't drift; any other Run begins in the pass that sees it
                uint32_t early = e.runActive() ? e.runElapsedMs() : 0;
                CHECK(early <= catchUpMs, "seed %u track %d pass %u: Run began %u ms before its pass (catch-up %u)",
                    seed, t + 1, pass, early, catchUpMs);
                runStartTick[t] = tick - early;
                suspendedInRun[t] = false;
                seenStarted[t] = e.runsStarted();
            }
            if (e.runActive() && suspendLeft == 0) {
                CHECK(e.runElapsedMs() <= e.runDeclaredMs() + 1,
                    "seed %u track %d pass %u: elapsed %u declared %u", seed, t + 1, pass, e.runElapsedMs(), e.runDeclaredMs());
            }
        }

    };

    rig.onPass([&] () {
        ++pass;
        ++total.passes;

        if (g_failures - failuresBefore > 5) {
            return; // stop the flood; the seed already failed
        }

        auto &project = rig.project();

        // CV jacks
        for (int ch = 0; ch < CONFIG_CHANNEL_COUNT; ++ch) {
            int t = project.cvOutputTrack(ch);
            float v = rig.engine().cvOutput().channel(ch);
            uint16_t expected = calibration.cvOutput(ch).voltsToValue(v);
            CHECK(rig.dac(ch) == expected, "seed %u pass %u CV%d: DAC code %u, expected %u for %.4f V", seed, pass, ch + 1, rig.dac(ch), expected, v);
            if (!isEnvelope(rig, t)) {
                continue;
            }
            CHECK(std::isfinite(v), "seed %u pass %u CV%d: not finite (%f)", seed, pass, ch + 1, v);
            if (!std::isfinite(v)) {
                continue;
            }
            CHECK(v >= -5.f - Eps && v <= 5.f + Eps, "seed %u pass %u CV%d: %.4f V outside +-5 V", seed, pass, ch + 1, v);
            CHECK(v >= bands.low[t] - Eps && v <= bands.high[t] + Eps,
                "seed %u pass %u CV%d (track %d): %.4f V outside Level Range %.3f..%.3f V", seed, pass, ch + 1, t + 1, v, bands.low[t], bands.high[t]);

            total.minVolts = std::min(total.minVolts, v);
            total.maxVolts = std::max(total.maxVolts, v);
            total.maxStep = std::max(total.maxStep, std::fabs(v - prev[ch]));
            prev[ch] = v;
        }

        // gate jacks (Pulse depends on time within the pass, so only mute is checked for it)
        for (int ch = 0; ch < CONFIG_CHANNEL_COUNT; ++ch) {
            int t = project.gateOutputTrack(ch);
            if (!isEnvelope(rig, t)) {
                continue;
            }
            auto &e = rig.env(t);
            bool jack = rig.gateJack(ch);
            bool muted = project.playState().trackState(t).mute();
            if (muted) {
                CHECK(!jack, "seed %u pass %u gate%d (track %d): high while muted", seed, pass, ch + 1, t + 1);
                continue;
            }
            switch (rig.track(t).gateMode()) {
            case EnvelopeTrack::GateMode::Busy:
                CHECK(jack == e.runActive(), "seed %u pass %u gate%d (track %d): Busy gate %d, Run %d", seed, pass, ch + 1, t + 1, jack, e.runActive());
                break;
            case EnvelopeTrack::GateMode::Top: {
                bool inTop = e.runActive() && e.segment() == EnvelopeTrack::Envelope::Top;
                CHECK(jack == inTop, "seed %u pass %u gate%d (track %d): Top gate %d, in Top %d", seed, pass, ch + 1, t + 1, jack, inTop);
                break;
            }
            default:
                break;
            }
        }

        checkRuns();

        // CV inputs: random walks with occasional jumps
        if (pass % 5 == 0) {
            for (int c = 0; c < 4; ++c) {
                cvIn[c] = clamp(cvIn[c] + fz.normal(0.05f), -5.f, 5.f);
                if (fz.chance(0.001f)) {
                    cvIn[c] = fz.real(-5.f, 5.f);
                }
                rig.setCv(c, cvIn[c]);
            }
        }

        // engine suspended (file operation in progress): wait, then resume
        if (suspendLeft > 0) {
            if (--suspendLeft == 0) {
                rig.engine().resume();
                catchUpMs = rig.now() - suspendTick;
                checkRuns();
                catchUpMs = 0;
            }
            return;
        }

        // disruptions, about one every 1.5 s
        if (!fz.chance(1.f / 1500.f)) {
            return;
        }
        int t = fz.uniform(0, CONFIG_TRACK_COUNT - 1);
        int action = fz.uniform(0, 99);
        if (action < 6) {
            // Reset: Runs in progress end without End
            countKilled();
            rig.engine().clockReset();
            ++total.resets;
        } else if (action < 10) {
            rig.engine().clockStart();
        } else if (action < 20) {
            project.playState().selectTrackPattern(t, fz.uniform(0, 1));
        } else if (action < 30) {
            project.playState().toggleMuteTrack(t);
        } else if (action < 45) {
            rig.engine().queueEnvelopeTrigger(t);
        } else if (action < 68) {
            // edit an Envelope, possibly the one playing right now
            if (isEnvelope(rig, t)) {
                auto &e = rig.track(t).sequence(fz.uniform(0, 1)).envelope(fz.uniform(0, 3));
                if (fz.chance(0.5f)) {
                    fz.randomLevels(e);
                } else {
                    fz.randomEnvelope(e);
                }
                bands.widen(t, e);
                ++total.edits;
            }
        } else if (action < 76) {
            if (isEnvelope(rig, t)) {
                rig.track(t).setTimeScaleIndex(fz.uniform(0, 100));
                rig.track(t).setEventBias(fz.uniform(-100, 100));
            }
        } else if (action < 86) {
            // file operation: the engine is suspended for a while, then catches up
            rig.engine().suspend();
            suspendTick = rig.now();
            suspendLeft = fz.uniform(20, 3000);
            for (int i = 0; i < CONFIG_TRACK_COUNT; ++i) {
                suspendedInRun[i] = true;
            }
            ++total.suspends;
        } else if (action < 93) {
            // save and reload the project mid-run (as loading a project slot does)
            auto data = writeProject(project);
            countKilled(); // loading resets Envelope Tracks like Reset
            rig.engine().suspend();
            bool ok = readProject(project, data);
            rig.engine().resume();
            checkRuns();
            CHECK(ok, "seed %u pass %u: reload failed", seed, pass);
            CHECK(writeProject(project) == data, "seed %u pass %u: reloaded project re-saves differently", seed, pass);
            ++total.reloads;
        } else {
            // switch the track between Envelope and Note, as the Layout page does
            if (isEnvelope(rig, t)) {
                retiredRuns += rig.env(t).runsStarted();
            }
            rig.engine().lock();
            if (isEnvelope(rig, t)) {
                project.setTrackMode(t, Track::TrackMode::Note);
                forgetTrack(t);
            } else {
                project.setTrackMode(t, Track::TrackMode::Envelope);
                fz.randomTrack(project.track(t).envelopeTrack());
                bands.reset(t);
                bands.widen(t, project.track(t).envelopeTrack());
                forgetTrack(t);
            }
            rig.engine().unlock();
            checkRuns();
            ++total.modeSwitches;
        }
    });

    rig.run(passes);
    rig.onPass(nullptr);

    // the final random patch saves and loads byte for byte
    auto data = writeProject(rig.project());
    std::unique_ptr<Project> loaded(new Project());
    CHECK(readProject(*loaded, data), "seed %u: final project does not read back", seed);
    CHECK(writeProject(*loaded) == data, "seed %u: final project re-saves differently", seed);

    total.runs += retiredRuns;
    for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
        if (isEnvelope(rig, t)) {
            total.runs += rig.env(t).runsStarted();
        }
    }
    return g_failures == failuresBefore;
}

int main(int argc, char *argv[]) {
    uint32_t first = 1;
    uint32_t seeds = 100;
    uint32_t minutes = 10;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--first") && i + 1 < argc) {
            first = std::strtoul(argv[++i], nullptr, 0);
        } else if (!std::strcmp(argv[i], "--seeds") && i + 1 < argc) {
            seeds = std::strtoul(argv[++i], nullptr, 0);
        } else if (!std::strcmp(argv[i], "--minutes") && i + 1 < argc) {
            minutes = std::strtoul(argv[++i], nullptr, 0);
        }
    }

    std::printf("Envelope fuzz: seeds %u..%u, %u simulated minutes each\n", first, first + seeds - 1, minutes);
    auto t0 = std::chrono::steady_clock::now();
    Stats total;
    std::vector<uint32_t> failed;
    for (uint32_t i = 0; i < seeds; ++i) {
        uint32_t seed = first + i;
        if (!fuzzSeed(seed, minutes, total)) {
            failed.push_back(seed);
        }
        if ((i + 1) % 25 == 0 || i + 1 == seeds) {
            double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            std::printf("  %u/%u seeds, %zu failed, %.1f simulated hours, %.0f s wall\n",
                i + 1, seeds, failed.size(), total.passes / 3600000.0, wall);
            std::fflush(stdout);
        }
    }

    std::printf("CV outputs seen: %.4f V .. %+.4f V, largest change in one 1 ms pass %.3f V\n",
        total.minVolts, total.maxVolts, total.maxStep);
    std::printf("Runs %llu, Resets %llu, live edits %llu, suspends %llu, reloads %llu, mode switches %llu\n",
        (unsigned long long)total.runs, (unsigned long long)total.resets, (unsigned long long)total.edits,
        (unsigned long long)total.suspends, (unsigned long long)total.reloads, (unsigned long long)total.modeSwitches);
    std::printf("Seeds across the tick wrap %llu, seeds with CV routes %llu\n",
        (unsigned long long)total.wrapSeeds, (unsigned long long)total.routedSeeds);
    if (!failed.empty()) {
        std::printf("Failed seeds:");
        for (auto s : failed) std::printf(" %u", s);
        std::printf("\n");
    }
    std::printf("%s (%d failures)\n", g_failures ? "FAILED" : "PASSED", g_failures);
    return g_failures ? 1 : 0;
}
