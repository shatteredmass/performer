// Envelope Track catch-up test in the desktop simulator.
//
// A late engine pass (engine suspended for a file operation, or locked) must not change what the
// Envelope Tracks do: once the engine is running again, every track must be exactly where it would
// have been without the gap. Same Runs, same Envelopes, same Segments, same timing.
//
// Each seed builds a random web with every Chance at 0% or 100% and fixed lengths, so it is fully
// deterministic. It plays the web twice from the same start: once with no gaps (the reference),
// once with random suspends and locks. After every pass where the engine is running, the state of
// every track must equal the reference at the same tick.
//
//   envelope_catchup                            200 seeds x 2 simulated minutes
//   envelope_catchup --seeds 1000 --minutes 10  a long run
//   envelope_catchup --first 4711 --seeds 1     reproduce one seed

#include "envelope_rig.h"

#include <random>

struct TrackState {
    uint32_t runsStarted;
    uint32_t endsFired;
    bool runActive;
    int runEnvelopeIndex;
    int segment;
    uint32_t runElapsedMs;
    uint32_t runDeclaredMs;

    bool operator==(const TrackState &o) const {
        return runsStarted == o.runsStarted && endsFired == o.endsFired && runActive == o.runActive &&
            runEnvelopeIndex == o.runEnvelopeIndex && segment == o.segment &&
            runElapsedMs == o.runElapsedMs && runDeclaredMs == o.runDeclaredMs;
    }
};

static TrackState trackState(Rig &rig, int t) {
    auto &e = rig.env(t);
    return { e.runsStarted(), e.endsFired(), e.runActive(), e.runActive() ? e.runEnvelopeIndex() : -1,
        e.runActive() ? e.segment() : -1, e.runElapsedMs(), e.runDeclaredMs() };
}

static uint64_t stateHash(Rig &rig) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h] (uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
        auto s = trackState(rig, t);
        mix(s.runsStarted); mix(s.endsFired); mix(s.runActive); mix(uint32_t(s.runEnvelopeIndex));
        mix(uint32_t(s.segment)); mix(s.runElapsedMs); mix(s.runDeclaredMs);
    }
    return h;
}

static void printStates(Rig &rig, const char *label) {
    std::printf("    %s:", label);
    for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
        auto s = trackState(rig, t);
        std::printf(" [T%d %u/%u %s e%d s%d %u/%u]", t + 1, s.runsStarted, s.endsFired, s.runActive ? "run" : "idle",
            s.runEnvelopeIndex, s.segment, s.runElapsedMs, s.runDeclaredMs);
    }
    std::printf("\n");
}

static Configure randomWeb(uint32_t seed) {
    return [seed] (Project &p) {
        std::mt19937 rng(seed);
        auto uniform = [&] (int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng); };
        auto chance = [&] (float c) { return std::uniform_real_distribution<float>(0.f, 1.f)(rng) < c; };

        // lengths: mostly short (dense same-instant traffic), some long; Top often 0
        auto length = [&] (bool top) {
            if (top && chance(0.4f)) {
                return int(Zero);
            }
            int kind = uniform(0, 9);
            if (kind < 4) return indexForMs(float(uniform(1, 5)));
            if (kind < 8) return indexForMs(float(uniform(5, 200)));
            return indexForMs(float(uniform(200, 5000)));
        };

        makeEnvelopeTracks(p, CONFIG_TRACK_COUNT);
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
            auto &track = p.track(t).envelopeTrack();
            track.setAutoStart(t == 0 || chance(0.2f));
            auto &sequence = track.sequence(0);
            sequence.setEnvelopeCount(uniform(1, 4));
            sequence.setPlayOrder(EnvelopeTrack::PlayOrder::InOrder);
            for (int i = 0; i < 4; ++i) {
                auto &e = sequence.envelope(i);
                setFixed(e, length(false), length(true), length(false));
                for (int ev = 0; ev < 4; ++ev) {
                    bool on = chance(0.35f);
                    e.setChance(Event(ev), on ? EnvelopeTrack::ChanceMax : 0);
                    e.setTargets(Event(ev), on ? uniform(1, 255) : 0);
                }
            }
        }
        // keep the web alive: track 1 always loops on its own End
        for (int i = 0; i < 4; ++i) {
            auto &e = p.track(0).envelopeTrack().sequence(0).envelope(i);
            e.setChance(Event::End, EnvelopeTrack::ChanceMax);
            e.setTargets(Event::End, e.targets(Event::End) | 1);
        }
    };
}

struct Result {
    bool ok = true;
    bool truncated = false;
    uint32_t gaps = 0;
    uint64_t gapMs = 0;
    uint32_t runs = 0;
    uint32_t longestGap = 0;
};

static Result runSeed(uint32_t seed, uint32_t passes) {
    Result result;
    std::mt19937 rng(seed ^ 0x5bd1e995u);
    bool wrap = std::uniform_int_distribution<int>(0, 3)(rng) == 0;
    uint32_t startTick = wrap ? uint32_t(0xffffffffu - std::uniform_int_distribution<uint32_t>(0, passes - 1)(rng)) : 0;

    // reference: no gaps
    std::vector<uint64_t> reference;
    reference.reserve(passes);
    {
        Rig rig(randomWeb(seed), startTick);
        rig.onPass([&] () { reference.push_back(stateHash(rig)); });
        rig.run(passes);
    }

    // with gaps
    Rig rig(randomWeb(seed), startTick);
    uint32_t pass = 0;
    int gapLeft = 0;
    bool locked = false;
    int failures = 0;
    auto compare = [&] (const char *when) {
        // a gap too long to replay within Engine::MaxEnvelopeReplaySteps is caught up inexactly
        // by design: from there on this seed can't be compared with the reference
        if (rig.engine().envelopeReplayTruncations() > 0) {
            result.truncated = true;
            return;
        }
        if (failures < 3 && stateHash(rig) != reference[pass - 1]) {
            ++failures;
            result.ok = false;
            CHECK(false, "seed %u pass %u (%s): state differs from the reference (gaps so far %u)", seed, pass, when, result.gaps);
            if (failures == 1) {
                // replay the reference to the same pass to show both
                Rig ref(randomWeb(seed), startTick);
                ref.run(pass);
                printStates(ref, "reference");
                printStates(rig, "with gaps");
            }
        }
    };
    rig.onPass([&] () {
        ++pass;
        if (gapLeft > 0) {
            if (--gapLeft == 0) {
                if (locked) {
                    rig.engine().unlock();
                    locked = false;
                } else {
                    rig.engine().resume();
                }
                compare("first pass back");
            }
            return;
        }
        compare("normal pass");
        // no gap may still be open at the end
        if (pass + 6000 < passes && std::uniform_int_distribution<int>(0, 999)(rng) == 0) {
            int kind = std::uniform_int_distribution<int>(0, 9)(rng);
            gapLeft = kind < 5 ? std::uniform_int_distribution<int>(1, 10)(rng)
                    : kind < 9 ? std::uniform_int_distribution<int>(10, 500)(rng)
                               : std::uniform_int_distribution<int>(500, 5000)(rng);
            if (std::uniform_int_distribution<int>(0, 1)(rng)) {
                rig.engine().lock();
                locked = true;
            } else {
                rig.engine().suspend();
            }
            if (std::getenv("CATCHUP_TRACE")) {
                std::printf("  pass %u tick %u: %s for %d\n", pass, rig.now() - 1, locked ? "lock" : "suspend", gapLeft);
                printStates(rig, "at gap start");
            }
            ++result.gaps;
            result.gapMs += gapLeft;
            result.longestGap = std::max<uint32_t>(result.longestGap, gapLeft);
        }
    });
    rig.run(passes);
    for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
        result.runs += rig.env(t).runsStarted();
    }
    return result;
}

// Worst case for the replay after a gap: all 8 tracks play 2 ms Runs (1 ms Rise, no Top, 1 ms
// Fall) and every Event Triggers every track. Times the first pass back after gaps of growing
// length. Desktop time; scale for the Cortex-M4 before drawing conclusions.
static void bench() {
    Configure dense = [] (Project &p) {
        makeEnvelopeTracks(p, CONFIG_TRACK_COUNT);
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) {
            auto &track = p.track(t).envelopeTrack();
            track.setAutoStart(true);
            auto &e = track.sequence(0).envelope(0);
            setFixed(e, Ms1, Zero, Ms1);
            for (int ev = 0; ev < 4; ++ev) {
                e.setChance(Event(ev), EnvelopeTrack::ChanceMax);
                e.setTargets(Event(ev), 0xff);
            }
        }
    };
    std::printf("Replay cost, dense web (8 tracks, 2 ms Runs, every Event -> every track)\n");
    for (int gap : { 10, 100, 1000, 5000, 10000, 30000, 60000 }) {
        Rig rig(dense);
        rig.run(100);
        uint32_t runsBefore = 0;
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) runsBefore += rig.env(t).runsStarted();
        rig.engine().suspend();
        rig.run(gap);
        auto t0 = std::chrono::steady_clock::now();
        rig.engine().resume();
        double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        uint32_t runs = 0;
        for (int t = 0; t < CONFIG_TRACK_COUNT; ++t) runs += rig.env(t).runsStarted();
        std::printf("  gap %6d ms: first pass back %9.0f us, %7u Runs replayed\n", gap, us, runs - runsBefore);
    }
}

int main(int argc, char *argv[]) {
    uint32_t first = 1, seeds = 200, minutes = 2;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--bench")) {
            bench();
            return 0;
        }
        if (!std::strcmp(argv[i], "--first") && i + 1 < argc) {
            first = std::strtoul(argv[++i], nullptr, 0);
        } else if (!std::strcmp(argv[i], "--seeds") && i + 1 < argc) {
            seeds = std::strtoul(argv[++i], nullptr, 0);
        } else if (!std::strcmp(argv[i], "--minutes") && i + 1 < argc) {
            minutes = std::strtoul(argv[++i], nullptr, 0);
        }
    }

    g_case = "catch-up";
    std::printf("Envelope catch-up: seeds %u..%u, %u simulated minutes each\n", first, first + seeds - 1, minutes);
    uint32_t failed = 0, truncated = 0;
    uint64_t gaps = 0, gapMs = 0, runs = 0;
    uint32_t longest = 0;
    auto t0 = std::chrono::steady_clock::now();
    for (uint32_t s = first; s < first + seeds; ++s) {
        auto result = runSeed(s, minutes * 60000);
        failed += result.ok ? 0 : 1;
        truncated += result.truncated ? 1 : 0;
        gaps += result.gaps;
        gapMs += result.gapMs;
        runs += result.runs;
        longest = std::max(longest, result.longestGap);
        if (!result.ok) {
            std::printf("  seed %u FAILED\n", s);
        }
        std::fflush(stdout);
    }
    double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("Runs %llu, gaps %llu (%.1f simulated s in all, longest %u ms), %.0f s wall\n",
        (unsigned long long)runs, (unsigned long long)gaps, gapMs * 0.001, longest, wall);
    std::printf("Seeds compared only up to a replay past Engine::MaxEnvelopeReplaySteps: %u\n", truncated);
    std::printf("%s (%u of %u seeds failed)\n", failed ? "FAILED" : "PASSED", failed, seeds);
    return failed ? 1 : 0;
}
