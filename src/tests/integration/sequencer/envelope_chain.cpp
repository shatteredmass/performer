// Envelope Track tests in the desktop simulator (SPEC.md section 8, done-when items 1-3).
//
// Runs headless: drives sim::Simulator directly (no window), one engine pass per simulated ms.
//
//   envelope_chain                  behavior checks + 10-seed chain soak, a simulated hour each
//   envelope_chain --seconds 60     same, shorter soak while iterating
//   envelope_chain --seed 42        soak a single seed

#include "envelope_rig.h"

#include "ui/model/EnvelopeSequenceListModel.h"

//----------------------------------------
// Behavior checks
//----------------------------------------

static void testLengthScale() {
    g_case = "length scale";
    CHECK(EnvelopeTrack::lengthIndexToMs(Ms1) == 1.f, "index 0 = %f ms", EnvelopeTrack::lengthIndexToMs(Ms1));
    CHECK(std::fabs(EnvelopeTrack::lengthIndexToMs(S1) - 1000.f) < 0.01f, "1 s index = %f ms", EnvelopeTrack::lengthIndexToMs(S1));
    CHECK(std::fabs(EnvelopeTrack::lengthIndexToMs(H1) - 3600000.f) < 1.f, "max index = %f ms", EnvelopeTrack::lengthIndexToMs(H1));
    CHECK(EnvelopeTrack::lengthIndexToMs(Zero) == 0.f, "zero index");
    float maxStep = 0.f;
    for (int i = 1; i <= H1; ++i) {
        float ratio = EnvelopeTrack::lengthIndexToMs(i) / EnvelopeTrack::lengthIndexToMs(i - 1);
        CHECK(ratio > 1.f, "not increasing at %d", i);
        maxStep = std::max(maxStep, ratio - 1.f);
    }
    CHECK(maxStep < 0.016f, "max step %.3f%%", maxStep * 100.f);
    std::printf("  length scale: max step %.3f%%\n", maxStep * 100.f);

    CHECK(std::fabs(EnvelopeTrack::timeScaleFromIndex(0) - 0.1f) < 1e-5f, "time scale min");
    CHECK(EnvelopeTrack::timeScaleFromIndex(50) == 1.f, "time scale x1");
    CHECK(std::fabs(EnvelopeTrack::timeScaleFromIndex(100) - 10.f) < 1e-4f, "time scale max");

    for (int r = 0; r < int(EnvelopeTrack::Response::Last); ++r) {
        auto response = EnvelopeTrack::Response(r);
        float last = -1.f;
        for (int i = 0; i <= 100; ++i) {
            float y = EnvelopeTrack::applyResponse(response, i * 0.01f);
            CHECK(y >= last, "response %d not monotonic", r);
            last = y;
        }
        CHECK(EnvelopeTrack::applyResponse(response, 0.f) == 0.f && EnvelopeTrack::applyResponse(response, 1.f) == 1.f, "response %d ends", r);
    }
}

static void testRunTiming() {
    g_case = "run timing";
    // defaults: Rise 1 s, Top 0, Fall 1 s, 0..5 V, Lin, Busy gate
    Rig rig([] (Project &p) { makeEnvelopeTracks(p, 1); });

    CHECK(!rig.env(0).runActive(), "idle at start");
    CHECK(rig.cv(0) == 0.f, "idle cv %f", rig.cv(0));
    CHECK(!rig.gate(0), "idle gate");

    rig.env(0).trigger();
    uint32_t t0 = rig.now();
    CHECK(rig.env(0).runActive() && rig.env(0).runsStarted() == 1, "trigger starts a run");
    CHECK(rig.gate(0), "busy gate high");

    rig.run(500);
    CHECK(std::fabs(rig.cv(0) - 2.5f) < 0.01f, "mid-rise cv %f", rig.cv(0));

    rig.run(500); // now = t0 + 1000: boundary is reached in the next pass
    CHECK(rig.env(0).segment() == EnvelopeTrack::Envelope::Rise, "still rising before boundary pass");
    rig.run(1);
    CHECK(rig.env(0).segment() == EnvelopeTrack::Envelope::Fall, "Top 0 passes straight into Fall");
    CHECK(std::fabs(rig.cv(0) - 5.f) < 0.01f, "peak cv %f", rig.cv(0));

    rig.run(t0 + 2000 - rig.now());
    CHECK(rig.env(0).runActive(), "still running at t0+1999");
    rig.run(1);
    CHECK(!rig.env(0).runActive(), "idle after exactly 2000 ms");
    CHECK(rig.env(0).endsFired() == 1, "End fired once");
    CHECK(rig.cv(0) == 0.f, "back to low");
    CHECK(!rig.gate(0), "gate low after End");
}

static void testIgnoreTriggerDuringRun() {
    g_case = "ignore during run";
    Rig rig([] (Project &p) { makeEnvelopeTracks(p, 1); });
    rig.env(0).trigger();
    uint32_t t0 = rig.now();
    rig.run(700);
    rig.env(0).trigger();
    rig.engine().queueEnvelopeTrigger(0);
    rig.run(1);
    CHECK(rig.env(0).runsStarted() == 1, "runs %u", rig.env(0).runsStarted());
    rig.run(t0 + 2001 - rig.now());
    CHECK(!rig.env(0).runActive(), "ended on original schedule");
    rig.run(500);
    CHECK(!rig.env(0).runActive(), "trigger was not queued");
}

static void testEndLoopsOwnTrack() {
    g_case = "End -> own track";
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 1);
        auto &e = p.track(0).envelopeTrack().sequence(0).envelope(0);
        e.setChance(Event::End, EnvelopeTrack::ChanceMax);
        e.setTargets(Event::End, 1 << 0);
    });
    rig.env(0).trigger();
    bool gateDropped = false;
    rig.onPass([&] () { gateDropped |= !rig.gate(0); });
    rig.run(10000);
    rig.onPass(nullptr);
    // 10000 passes from t0 hold starts at t0, +2 s, +4 s, +6 s, +8 s
    CHECK(rig.env(0).runsStarted() == 5, "runs %u (expect 5 in 10 s of 2 s runs)", rig.env(0).runsStarted());
    CHECK(rig.env(0).endsFired() == 4, "ends %u", rig.env(0).endsFired());
    CHECK(!gateDropped, "busy gate stays high across the loop");
}

static void testTopSegmentAndGates() {
    g_case = "top and gates";
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 3);
        for (int t = 0; t < 3; ++t) {
            auto &e = p.track(t).envelopeTrack().sequence(0).envelope(0);
            setFixed(e, indexForMs(100), t == 1 ? Zero : indexForMs(100), indexForMs(100));
            e.setLevelLow(-2000);
            e.setLevelHigh(3000);
        }
        p.track(0).envelopeTrack().setGateMode(EnvelopeTrack::GateMode::Top);
        p.track(1).envelopeTrack().setGateMode(EnvelopeTrack::GateMode::Top);
        p.track(2).envelopeTrack().setGateMode(EnvelopeTrack::GateMode::Pulse);
        p.track(2).envelopeTrack().setPulseEvents(1 << int(Event::Peak));
    });
    CHECK(near(rig.cv(0), -2.f), "idle at low before any run: %f", rig.cv(0));

    int topGateMs[3] = { 0, 0, 0 };
    rig.onPass([&] () { for (int t = 0; t < 3; ++t) topGateMs[t] += rig.gate(t); });
    for (int t = 0; t < 3; ++t) {
        rig.env(t).trigger();
    }
    rig.run(400);
    rig.onPass(nullptr);
    uint32_t rise = EnvelopeTrack::lengthIndexToMs(indexForMs(100)) + 0.5f;
    CHECK(std::abs(topGateMs[0] - int(rise)) <= 1, "Top gate high for the Top length: %d ms (top %u)", topGateMs[0], rise);
    CHECK(topGateMs[1] == 0, "Top of 0 gives no gate: %d ms", topGateMs[1]);
    CHECK(topGateMs[2] == 10, "pulse is 10 ms: %d ms", topGateMs[2]);
}

static void testInOrderAndPatterns() {
    g_case = "play order";
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 1);
        auto &seq = p.track(0).envelopeTrack().sequence(0);
        seq.setEnvelopeCount(3);
        for (int i = 0; i < 4; ++i) {
            setFixed(seq.envelope(i), Ms1, Zero, Ms1);
        }
        auto &seq1 = p.track(0).envelopeTrack().sequence(1);
        seq1.setEnvelopeCount(2);
        for (int i = 0; i < 4; ++i) {
            setFixed(seq1.envelope(i), Ms1, Zero, Ms1);
        }
    });
    auto playOne = [&] () { rig.env(0).trigger(); int index = rig.env(0).runEnvelopeIndex(); rig.run(5); return index; };

    int order[5];
    for (int i = 0; i < 5; ++i) order[i] = playOne();
    CHECK(order[0] == 0 && order[1] == 1 && order[2] == 2 && order[3] == 0 && order[4] == 1,
        "in order: %d %d %d %d %d", order[0], order[1], order[2], order[3], order[4]);

    // a mute request is not a pattern change and must not restart the order
    rig.project().playState().toggleMuteTrack(0);
    rig.run(2);
    CHECK(playOne() == 2, "mute keeps play order");
    rig.project().playState().toggleMuteTrack(0);
    rig.run(2);

    // pattern change restarts at Envelope 1 of the new pattern
    rig.project().playState().selectTrackPattern(0, 1);
    rig.run(2);
    CHECK(playOne() == 0, "pattern change restarts order");
    CHECK(playOne() == 1, "second run in new pattern");
    CHECK(playOne() == 0, "wraps after new Envelope Count");

    // random: any of the first Envelope Count, repeats allowed
    rig.track(0).sequence(1).setPlayOrder(EnvelopeTrack::PlayOrder::Random);
    rig.track(0).sequence(1).setEnvelopeCount(3);
    int counts[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < 300; ++i) counts[playOne()]++;
    CHECK(counts[3] == 0 && counts[0] > 60 && counts[1] > 60 && counts[2] > 60,
        "random spread %d %d %d %d", counts[0], counts[1], counts[2], counts[3]);
}

static void testSnapshot() {
    g_case = "run snapshot";
    Rig rig([] (Project &p) { makeEnvelopeTracks(p, 1); });
    rig.env(0).trigger();
    uint32_t t0 = rig.now();
    rig.run(100);
    // edit the playing Envelope and switch pattern mid-run
    setFixed(rig.envelope(0, 0), H1, H1, H1);
    rig.envelope(0, 0).setLevelHigh(1000);
    rig.project().playState().selectTrackPattern(0, 3);
    rig.run(400);
    CHECK(std::fabs(rig.cv(0) - 2.5f) < 0.01f, "level follows the snapshot: %f", rig.cv(0));
    rig.run(t0 + 2001 - rig.now());
    CHECK(!rig.env(0).runActive(), "run keeps its original 2 s length");
}

static void testTransport() {
    g_case = "transport";
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 2);
        p.track(1).envelopeTrack().setAutoStart(true);
        auto &e = p.track(0).envelopeTrack().sequence(0).envelope(0);
        e.setLevelLow(-1000);
    });
    rig.run(2);
    CHECK(rig.env(1).runsStarted() == 1, "Auto Start on load");
    CHECK(rig.env(0).runsStarted() == 0, "no Auto Start when off");

    rig.env(0).trigger();
    rig.run(300);

    // Play: Clock::Start calls reset() on every track engine; Envelope Runs must survive
    rig.engine().clockStart();
    rig.run(50);
    CHECK(rig.engine().clockRunning(), "clock running");
    CHECK(rig.env(0).runActive() && rig.env(1).runActive(), "Play does not stop Runs");
    CHECK(rig.env(0).runsStarted() == 1, "Play does not restart Runs");

    // Reset (the Stop button, like Note/Curve tracks): stop Runs, no End,
    // CV falls to low over 10 ms, then Auto Start fires again
    float before = rig.cv(0);
    rig.engine().clockReset();
    rig.run(1);
    uint32_t tReset = rig.now() - 1;
    CHECK(!rig.env(0).runActive(), "Reset stops the Run");
    CHECK(rig.env(0).endsFired() == 0, "Reset fires no End");
    CHECK(!rig.gate(0), "gate low after Reset");
    rig.run(tReset + 5 - rig.now());
    float mid = before + (-1.f - before) * 0.5f;
    CHECK(std::fabs(rig.cv(0) - mid) < 0.05f, "CV halfway down 5 ms after Reset: %f (expect %f)", rig.cv(0), mid);
    CHECK(rig.env(1).runsStarted() == 1, "Auto Start waits for the 10 ms fall");
    rig.run(tReset + 11 - rig.now());
    CHECK(near(rig.cv(0), -1.f), "CV at low 10 ms after Reset: %f", rig.cv(0));
    CHECK(rig.env(1).runActive() && rig.env(1).runsStarted() == 2, "Auto Start after Reset");
}

static void testSeeding() {
    g_case = "random seed";
    // unpinned generators mix in the CV inputs at each Run start: 1 mV of input noise
    // changes the whole sequence, so each boot plays a different web
    auto sequenceFor = [] (float noiseVolts, bool pinned) {
        Rig rig([] (Project &p) {
            makeEnvelopeTracks(p, 1);
            auto &seq = p.track(0).envelopeTrack().sequence(0);
            seq.setEnvelopeCount(4);
            seq.setPlayOrder(EnvelopeTrack::PlayOrder::Random);
            for (int i = 0; i < 4; ++i) setFixed(seq.envelope(i), Ms1, Zero, Ms1);
        });
        if (pinned) rig.env(0).setRng(1234);
        rig.setCv(3, noiseVolts);
        rig.run(2);
        uint32_t order = 0;
        for (int i = 0; i < 16; ++i) {
            rig.env(0).trigger();
            order = order * 4 + rig.env(0).runEnvelopeIndex();
            rig.run(3);
        }
        return order;
    };
    CHECK(sequenceFor(0.f, false) != sequenceFor(0.001f, false), "input noise changes an unpinned sequence");
    CHECK(sequenceFor(0.f, false) == sequenceFor(0.f, false), "same inputs, same sequence (sim is deterministic)");
    CHECK(sequenceFor(0.f, true) == sequenceFor(0.001f, true), "a pinned seed ignores the inputs");
}

static void testChanceAndBias() {
    g_case = "chance and bias";
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 4);
        auto &e = p.track(0).envelopeTrack().sequence(0).envelope(0);
        setFixed(e, Ms1, Zero, Ms1);
        e.setChance(Event::Start, EnvelopeTrack::ChanceMax / 2);
        e.setTargets(Event::Start, (1 << 1) | (1 << 2) | (1 << 3));
        for (int t = 1; t < 4; ++t) {
            setFixed(p.track(t).envelopeTrack().sequence(0).envelope(0), Ms1, Zero, Ms1);
        }
    });
    auto fire = [&] (int n) {
        for (int i = 0; i < n; ++i) { rig.env(0).trigger(); rig.run(3); }
        return rig.env(1).runsStarted() + rig.env(2).runsStarted() + rig.env(3).runsStarted();
    };
    uint32_t started = fire(1000);
    CHECK(started > 1350 && started < 1650, "50%% chance per target: %u of 3000", started);

    rig.track(0).setEventBias(100);
    uint32_t before = started;
    started = fire(100);
    CHECK(started - before == 300, "bias +100%% always fires: %u of 300", started - before);

    rig.track(0).setEventBias(-100);
    before = started;
    started = fire(100);
    CHECK(started - before == 0, "bias -100%% never fires: %u", started - before);

    // chance 0 + bias raises it
    rig.envelope(0, 0).setChance(Event::Start, 0);
    rig.track(0).setEventBias(25);
    before = started;
    started = fire(1000);
    CHECK(started - before > 600 && started - before < 900, "0%% + 25%% bias: %u of 3000", started - before);
}

static void testSameInstantChain() {
    g_case = "same-instant chain";
    // 0.End -> 1, 1.Start -> 2, 2.Start -> 0 (0 is idle again, so it restarts in the same pass)
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 3);
        for (int t = 0; t < 3; ++t) {
            setFixed(p.track(t).envelopeTrack().sequence(0).envelope(0), indexForMs(50), Zero, indexForMs(50));
        }
        auto e = [&] (int t) -> EnvelopeTrack::Envelope & { return p.track(t).envelopeTrack().sequence(0).envelope(0); };
        e(0).setChance(Event::End, 16); e(0).setTargets(Event::End, 1 << 1);
        e(1).setChance(Event::Start, 16); e(1).setTargets(Event::Start, 1 << 2);
        e(2).setChance(Event::Start, 16); e(2).setTargets(Event::Start, 1 << 0);
    });
    rig.env(0).trigger();
    bool sawIdle0 = false;
    uint32_t start = rig.now();
    rig.onPass([&] () { if (rig.now() - start > 5 && !rig.env(0).runActive()) sawIdle0 = true; });
    rig.run(150);
    rig.onPass(nullptr);
    CHECK(rig.env(1).runsStarted() >= 1 && rig.env(2).runsStarted() >= 1, "chain reached tracks 2 and 3");
    CHECK(rig.env(0).runsStarted() >= 2, "track 1 restarted via the chain: %u", rig.env(0).runsStarted());
    CHECK(!sawIdle0, "track 1 restarted in the same engine pass as its End");
}

static void testTriggerInput() {
    g_case = "trigger input";
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 1);
        auto &track = p.track(0).envelopeTrack();
        track.setTriggerInput(EnvelopeTrack::TriggerInput::CvIn2);
        track.setTriggerThreshold(1000);
        setFixed(track.sequence(0).envelope(0), Ms1, Zero, Ms1);
    });
    rig.setCv(1, 0.f);
    rig.run(5);
    CHECK(rig.env(0).runsStarted() == 0, "no trigger at 0 V");
    rig.setCv(1, 1.2f);
    rig.run(5);
    CHECK(rig.env(0).runsStarted() == 1, "rising past threshold triggers: %u", rig.env(0).runsStarted());
    rig.setCv(1, 0.95f);   // below threshold, not below threshold - 0.1 V
    rig.run(5);
    rig.setCv(1, 1.2f);
    rig.run(5);
    CHECK(rig.env(0).runsStarted() == 1, "wobble near the line fires once: %u", rig.env(0).runsStarted());
    rig.setCv(1, 0.85f);
    rig.run(5);
    rig.setCv(1, 1.2f);
    rig.run(5);
    CHECK(rig.env(0).runsStarted() == 2, "re-armed below threshold - 0.1 V: %u", rig.env(0).runsStarted());
    rig.run(100);
    CHECK(rig.env(0).runsStarted() == 2, "held high does not retrigger: %u", rig.env(0).runsStarted());
}

static void testTriggerAtRunEnd() {
    g_case = "trigger at run end";
    // a CV Trigger in the same pass a Run reaches its End starts the next Run (SPEC 4.1)
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 1);
        auto &track = p.track(0).envelopeTrack();
        track.setTriggerInput(EnvelopeTrack::TriggerInput::CvIn2);
        track.setTriggerThreshold(1000);
    });
    rig.setCv(1, 0.f);
    rig.run(5);
    rig.env(0).trigger();
    uint32_t t0 = rig.now();
    rig.run(t0 + 2000 - rig.now());
    CHECK(rig.env(0).runActive(), "still running before the End pass");
    rig.setCv(1, 2.f);
    rig.run(1);
    CHECK(rig.env(0).runsStarted() == 2, "trigger at End starts a new run: %u", rig.env(0).runsStarted());

    // and the same when the End pass comes late
    rig.setCv(1, 0.f);
    rig.run(5);
    uint32_t t1 = rig.now() - 6;
    rig.run(t1 + 1900 - rig.now());
    rig.skip(300);
    rig.setCv(1, 2.f);
    rig.run(1);
    CHECK(rig.env(0).runsStarted() == 3, "trigger in a late End pass starts a new run: %u", rig.env(0).runsStarted());
}

static void testLatePassNoDrift() {
    g_case = "late pass";
    // End -> own track: a late pass must not lengthen the loop
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 2);
        auto &e = p.track(0).envelopeTrack().sequence(0).envelope(0);
        e.setChance(Event::End, EnvelopeTrack::ChanceMax);
        e.setTargets(Event::End, (1 << 0) | (1 << 1));
    });
    rig.env(0).trigger();
    uint32_t t0 = rig.now();
    rig.run(200);
    rig.env(1).trigger();             // track 2 busy until t0 + 2200
    rig.run(t0 + 1500 - rig.now());
    rig.skip(t0 + 2300 - rig.now());  // End at t0 + 2000 is processed 300 ms late
    rig.run(1);
    CHECK(rig.env(0).runsStarted() == 2, "loop restarted: %u", rig.env(0).runsStarted());
    CHECK(rig.env(0).runElapsedMs() == rig.now() - (t0 + 2000), "new run started at the End, elapsed %u", rig.env(0).runElapsedMs());
    CHECK(rig.env(1).runsStarted() == 1, "trigger sent while track 2 was busy is ignored: %u", rig.env(1).runsStarted());
    rig.run(t0 + 10000 - rig.now());
    CHECK(rig.env(0).runsStarted() == 5, "loop keeps the 2 s grid: %u", rig.env(0).runsStarted());
}

static void testThresholdFloor() {
    g_case = "threshold floor";
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 1);
        auto &track = p.track(0).envelopeTrack();
        track.setTriggerInput(EnvelopeTrack::TriggerInput::CvIn1);
        track.setTriggerThreshold(-5000);
        setFixed(track.sequence(0).envelope(0), Ms1, Zero, Ms1);
    });
    CHECK(rig.track(0).triggerThreshold() == EnvelopeTrack::TriggerThresholdMinMv, "threshold %d", rig.track(0).triggerThreshold());
    rig.setCv(0, -5.f);
    rig.run(5);
    rig.setCv(0, 0.f);
    rig.run(5);
    CHECK(rig.env(0).runsStarted() == 1, "lowest threshold still triggers: %u", rig.env(0).runsStarted());
}

static void testResetWithModeSwitch() {
    g_case = "reset with mode switch";
    // a Reset in the same pass as a switch to Envelope reaches the new track (Auto Start fires)
    Rig rig([] (Project &p) { makeEnvelopeTracks(p, 1); });
    rig.engine().lock();
    rig.project().setTrackMode(1, Track::TrackMode::Envelope);
    rig.track(1).setAutoStart(true);
    rig.engine().clockReset();
    rig.engine().unlock();
    rig.run(5);
    CHECK(rig.env(1).runsStarted() == 1, "Auto Start after Reset: %u runs", rig.env(1).runsStarted());
}


static void testPulseEvents() {
    g_case = "pulse events";
    // Rise, Top, Fall 100 ms each; count gate pulses over one Run for several sets of Pulse Events
    auto pulsesPerRun = [] (uint8_t events, bool zeroTop) {
        Rig rig([events, zeroTop] (Project &p) {
            makeEnvelopeTracks(p, 1);
            auto &track = p.track(0).envelopeTrack();
            track.setGateMode(EnvelopeTrack::GateMode::Pulse);
            track.setPulseEvents(events);
            setFixed(track.sequence(0).envelope(0), indexForMs(100), zeroTop ? Zero : indexForMs(100), indexForMs(100));
        });
        int pulses = 0;
        bool last = false;
        rig.onPass([&] () {
            bool gate = rig.gate(0);
            pulses += (gate && !last) ? 1 : 0;
            last = gate;
        });
        rig.env(0).trigger();
        rig.run(500);
        return pulses;
    };
    auto bit = [] (Event e) { return uint8_t(1 << int(e)); };
    CHECK(pulsesPerRun(0, false) == 0, "no Pulse Events: %d pulses", pulsesPerRun(0, false));
    CHECK(pulsesPerRun(bit(Event::End), false) == 1, "End: %d pulses", pulsesPerRun(bit(Event::End), false));
    uint8_t three = bit(Event::Start) | bit(Event::Release) | bit(Event::End);
    CHECK(pulsesPerRun(three, false) == 3, "Start+Release+End: %d pulses", pulsesPerRun(three, false));
    CHECK(pulsesPerRun(EnvelopeTrack::AllPulseEvents, false) == 4, "all: %d pulses", pulsesPerRun(EnvelopeTrack::AllPulseEvents, false));
    // Top of 0: Peak and Release are one instant, one pulse
    CHECK(pulsesPerRun(EnvelopeTrack::AllPulseEvents, true) == 3, "all, Top 0: %d pulses", pulsesPerRun(EnvelopeTrack::AllPulseEvents, true));

    g_case = "pulse events print";
    EnvelopeTrack track;
    auto printed = [&] (uint8_t events) {
        track.setPulseEvents(events);
        FixedStringBuilder<16> str;
        track.printPulseEvents(str);
        return std::string(str);
    };
    CHECK(printed(0) == "None", "%s", printed(0).c_str());
    CHECK(printed(bit(Event::Peak)) == "Peak", "%s", printed(bit(Event::Peak)).c_str());
    CHECK(printed(bit(Event::Peak) | bit(Event::End)) == "Peak+End", "%s", printed(bit(Event::Peak) | bit(Event::End)).c_str());
    CHECK(printed(three) == "S-RE", "%s", printed(three).c_str());
    CHECK(printed(EnvelopeTrack::AllPulseEvents) == "All", "%s", printed(EnvelopeTrack::AllPulseEvents).c_str());

    g_case = "pulse events from versions 32-34";
    // versions 32-34 stored one Pulse Event as its index: the same byte, read as a set from 35 on
    // (33 and 34 are the Tonnetz versions on master, before the set). Every track is an Envelope
    // track: the file holds the current layout under an older version, and 33/34 changed only Note
    // sequences, so none may be written.
    Rig rig([] (Project &p) { makeEnvelopeTracks(p, CONFIG_TRACK_COUNT); });
    for (uint32_t version : { uint32_t(ProjectVersion::Version32), uint32_t(ProjectVersion::Version33), uint32_t(ProjectVersion::Version34) }) {
        for (int e = 0; e < EnvelopeTrack::EventCount; ++e) {
            rig.track(0).setPulseEvents(uint8_t(e)); // the raw byte such a file would hold for Event e
            auto data = writeProject(rig.project(), version);
            rig.engine().suspend();
            bool ok = readProject(rig.project(), data);
            rig.engine().resume();
            CHECK(ok, "read failed");
            CHECK(rig.track(0).pulseEvents() == (1 << e), "version %u Event %d read as set %d", unsigned(version), e, rig.track(0).pulseEvents());
        }
    }
}


static void testTrackGateTrigger() {
    using TI = EnvelopeTrack::TriggerInput;
    g_case = "track gate trigger";
    // T1 Pulse on all four Events (100 ms Segments); T2 and T3 listen to T1 with 2 ms Envelopes
    {
        Rig rig([] (Project &p) {
            makeEnvelopeTracks(p, 3);
            auto &t1 = p.track(0).envelopeTrack();
            t1.setGateMode(EnvelopeTrack::GateMode::Pulse);
            t1.setPulseEvents(EnvelopeTrack::AllPulseEvents);
            setFixed(t1.sequence(0).envelope(0), indexForMs(100), indexForMs(100), indexForMs(100));
            for (int t = 1; t < 3; ++t) {
                auto &track = p.track(t).envelopeTrack();
                track.setTriggerInput(TI::Track1);
                setFixed(track.sequence(0).envelope(0), indexForMs(1), Zero, indexForMs(1));
            }
        });
        int runs[3] = { 0, 0, 0 };
        bool last[3] = { false, false, false };
        uint32_t firstMs[3] = { 0, 0, 0 };
        uint32_t t0 = rig.now();
        rig.onPass([&] () {
            for (int t = 0; t < 3; ++t) {
                bool active = rig.env(t).runActive();
                if (active && !last[t]) {
                    if (runs[t]++ == 0) firstMs[t] = rig.now() - t0;
                }
                last[t] = active;
            }
        });
        rig.env(0).trigger();
        rig.run(500);
        CHECK(runs[1] == 4 && runs[2] == 4, "one Run per pulse: T2 %d, T3 %d", runs[1], runs[2]);
        CHECK(firstMs[1] == firstMs[0], "T2 starts with T1's Start pulse: %u vs %u ms", firstMs[1], firstMs[0]);

        g_case = "track gate trigger, muted source";
        rig.project().playState().toggleMuteTrack(0);
        rig.run(10);
        runs[1] = 0;
        rig.env(0).trigger();
        rig.run(500);
        CHECK(!rig.gate(0), "muted T1 gate jack stays low");
        CHECK(runs[1] == 4, "muted T1 still triggers T2: %d", runs[1]);
    }

    g_case = "track gate trigger, Busy and later track";
    // T2 Gate Busy; T1 listens to T2, so it hears it one pass later
    {
        Rig rig([] (Project &p) {
            makeEnvelopeTracks(p, 2);
            p.track(0).envelopeTrack().setTriggerInput(TI::Track2);
            setFixed(p.track(0).envelopeTrack().sequence(0).envelope(0), indexForMs(20), Zero, indexForMs(20));
            p.track(1).envelopeTrack().setTriggerInput(TI::CvIn1);
            setFixed(p.track(1).envelopeTrack().sequence(0).envelope(0), indexForMs(100), Zero, indexForMs(100));
        });
        rig.setCv(0, 0.f);
        rig.run(10);
        // T2 starts inside a pass, after T1 has looked at its gate
        rig.setCv(0, 3.f);
        while (!rig.env(1).runActive()) {
            rig.run(1);
        }
        bool sameMs = rig.env(0).runActive();
        rig.run(1);
        CHECK(!sameMs && rig.env(0).runActive(), "T1 starts 1 ms after T2");
        rig.run(400);
        CHECK(!rig.env(0).runActive(), "Busy gives one Trigger per Run");
    }

    g_case = "track gate trigger, own track";
    {
        Rig rig([] (Project &p) { makeEnvelopeTracks(p, 8); });
        auto &track = rig.track(2);
        track.setTriggerInput(TI::Track3);
        CHECK(track.triggerInput() == TI::None, "can't listen to itself");
        track.setTriggerInput(TI::Track2);
        track.editTriggerInput(1, false);
        CHECK(track.triggerInput() == TI::Track4, "editing steps over T3: %d", int(track.triggerInput()));
        track.editTriggerInput(-1, false);
        CHECK(track.triggerInput() == TI::Track2, "and back: %d", int(track.triggerInput()));
        auto &last = rig.track(7);
        last.setTriggerInput(TI::Track7);
        last.editTriggerInput(5, false);
        CHECK(last.triggerInput() == TI::Track7, "T8 stops at T7: %d", int(last.triggerInput()));
        FixedStringBuilder<16> str;
        track.printTriggerInput(str);
        CHECK(std::string(str) == "T2", "prints %s", (const char *)str);
    }

    g_case = "track gate trigger, note track";
    // a Note track with gates on steps 1 and 5 of 16, at 120 BPM: two notes per 2 s bar
    {
        Rig rig([] (Project &p) {
            p.setTrackMode(1, Track::TrackMode::Envelope);
            auto &sequence = p.track(0).noteTrack().sequence(0);
            sequence.clear(); // the rig doesn't clear the project as booting does
            sequence.step(0).setGate(true);
            sequence.step(4).setGate(true);
            p.track(1).envelopeTrack().setTriggerInput(TI::Track1);
            setFixed(p.track(1).envelopeTrack().sequence(0).envelope(0), indexForMs(10), Zero, indexForMs(10));
        });
        int runs = 0;
        bool last = false;
        rig.onPass([&] () {
            bool active = rig.env(1).runActive();
            runs += (active && !last) ? 1 : 0;
            last = active;
        });
        rig.engine().clockStart();
        rig.run(4000 - 50);
        CHECK(runs == 4, "two bars, two notes each: %d Runs", runs);
    }
}


// standalone EnvelopeTrack bytes: 4 version bytes, then triggerInput @4, threshold @5, autoStart @7,
// gateMode @8, pulseEvents @9
static void readPatchedTrack(EnvelopeTrack &into, uint32_t version, int offset, uint8_t byte) {
    EnvelopeTrack source;
    source.clear();
    std::vector<uint8_t> data;
    VersionedSerializedWriter writer(
        [&data] (const void *p, size_t len) { auto b = static_cast<const uint8_t *>(p); data.insert(data.end(), b, b + len); },
        version
    );
    source.write(writer);
    data[offset] = byte;
    size_t pos = 0;
    VersionedSerializedReader reader(
        [&] (void *p, size_t len) {
            if (pos + len <= data.size()) { std::memcpy(p, data.data() + pos, len); }
            pos += len;
        },
        ProjectVersion::Latest
    );
    into.read(reader);
}

static void testTriggerEdges() {
    using TI = EnvelopeTrack::TriggerInput;
    auto bit = [] (Event e) { return uint8_t(1 << int(e)); };
    auto countRuns = [] (Rig &rig, int track, int &runs) {
        bool last = rig.env(track).runActive();
        rig.onPass([&rig, track, &runs, last] () mutable {
            bool active = rig.env(track).runActive();
            runs += (active && !last) ? 1 : 0;
            last = active;
        });
    };

    g_case = "edges: paste onto the source track";
    {
        Rig rig([] (Project &p) {
            makeEnvelopeTracks(p, 8);
            p.track(1).envelopeTrack().setTriggerInput(TI::Track3);
        });
        rig.model().clipBoard().copyTrack(rig.project().track(1));
        rig.model().clipBoard().pasteTrack(rig.project().track(2));
        CHECK(rig.track(2).triggerInput() == TI::None, "pasted T2 (listening to T3) onto T3: %d", int(rig.track(2).triggerInput()));
        rig.model().clipBoard().pasteTrack(rig.project().track(4));
        CHECK(rig.track(4).triggerInput() == TI::Track3, "pasted onto T5 it still listens to T3");

        // the clipboard shares its storage with sequences and patterns: copying a track after a
        // sequence must not take the sequence's bytes for a track mode and pointers
        for (int round = 0; round < 50; ++round) {
            rig.project().track(5).envelopeTrack().sequence(0).envelope(0).setLevelLow(round * 37 - 900);
            auto &clipBoard = rig.model().clipBoard();
            if (round % 2) {
                clipBoard.copyPattern(round % CONFIG_PATTERN_COUNT);
            } else {
                rig.project().setTrackMode(6, Track::TrackMode::Note);
                clipBoard.copyNoteSequence(rig.project().track(6).noteTrack().sequence(0));
            }
            clipBoard.copyTrack(rig.project().track(5));
            rig.project().setTrackMode(7, Track::TrackMode::Note);
            clipBoard.pasteTrack(rig.project().track(7));
            CHECK(rig.project().track(7).trackMode() == Track::TrackMode::Envelope &&
                  rig.track(7).sequence(0).envelope(0).levelLow() == round * 37 - 900, "round %d: track copy after another copy", round);
        }
    }

    g_case = "edges: track copy after a sequence copy";
    // the clipboard's first copy is a Note sequence whose second byte (its scale) reads as track
    // mode Envelope; a track copy into that storage must still build a real Envelope track
    {
        Rig rig([] (Project &p) {
            makeEnvelopeTracks(p, 2);
            p.track(1).envelopeTrack().sequence(0).envelope(0).setLevelLow(-1234);
        });
        rig.project().setTrackMode(3, Track::TrackMode::Note);
        auto &noteSequence = rig.project().track(3).noteTrack().sequence(0);
        noteSequence.setScale(int(Track::TrackMode::Envelope));
        auto &clipBoard = rig.model().clipBoard();
        clipBoard.copyNoteSequence(noteSequence);
        clipBoard.copyTrack(rig.project().track(1));
        clipBoard.pasteTrack(rig.project().track(0));
        CHECK(rig.track(0).sequence(0).envelope(0).levelLow() == -1234, "pasted Envelope track intact");
    }

    g_case = "edges: two tracks pulse each other";
    // T1 and T2 listen to each other, Pulse on End, 20 ms Runs: a loop, like patching gate to gate
    {
        Rig rig([&] (Project &p) {
            makeEnvelopeTracks(p, 2);
            for (int t = 0; t < 2; ++t) {
                auto &track = p.track(t).envelopeTrack();
                track.setTriggerInput(t == 0 ? TI::Track2 : TI::Track1);
                track.setGateMode(EnvelopeTrack::GateMode::Pulse);
                track.setPulseEvents(bit(Event::End));
                setFixed(track.sequence(0).envelope(0), indexForMs(10), Zero, indexForMs(10));
            }
        });
        rig.env(0).trigger();
        rig.run(10000);
        uint32_t a = rig.env(0).runsStarted(), b = rig.env(1).runsStarted();
        // a round trip is two 20 ms Runs plus up to 1 ms of listening delay each way
        CHECK(a >= 230 && a <= 251 && (a == b || a == b + 1), "ping-pong for 10 s: T1 %u, T2 %u Runs", a, b);
    }

    g_case = "edges: pulses closer than 10 ms";
    // Rise 4 ms with pulses on Start and Peak: the gate stays high, so the listener hears one Trigger
    {
        Rig rig([&] (Project &p) {
            makeEnvelopeTracks(p, 2);
            auto &t1 = p.track(0).envelopeTrack();
            t1.setGateMode(EnvelopeTrack::GateMode::Pulse);
            t1.setPulseEvents(bit(Event::Start) | bit(Event::Peak));
            setFixed(t1.sequence(0).envelope(0), indexForMs(4), indexForMs(100), indexForMs(100));
            p.track(1).envelopeTrack().setTriggerInput(TI::Track1);
            setFixed(p.track(1).envelopeTrack().sequence(0).envelope(0), indexForMs(1), Zero, indexForMs(1));
        });
        int runs = 0;
        countRuns(rig, 1, runs);
        int highMs = 0;
        rig.env(0).trigger();
        for (int i = 0; i < 300; ++i) {
            rig.run(1);
            highMs += rig.gate(0) ? 1 : 0;
        }
        CHECK(runs == 1, "one Trigger for two close pulses: %d", runs);
        int rise = int(EnvelopeTrack::lengthIndexToMs(indexForMs(4)) + 0.5f);
        CHECK(highMs >= rise + 9 && highMs <= rise + 11, "gate high for Rise + 10 ms: %d ms (Rise %d)", highMs, rise);
    }

    g_case = "edges: source chosen while its gate is high";
    {
        Rig rig([] (Project &p) {
            makeEnvelopeTracks(p, 2);
            setFixed(p.track(0).envelopeTrack().sequence(0).envelope(0), indexForMs(100), Zero, indexForMs(100));
            setFixed(p.track(1).envelopeTrack().sequence(0).envelope(0), indexForMs(5), Zero, indexForMs(5));
        });
        int runs = 0;
        countRuns(rig, 1, runs);
        rig.env(0).trigger();
        rig.run(50);
        rig.track(1).setTriggerInput(TI::Track1); // T1 is mid-Run, Busy gate high
        rig.run(300);
        CHECK(runs == 0, "no Trigger from a gate that was already high: %d", runs);
        rig.env(0).trigger();
        rig.run(300);
        CHECK(runs == 1, "the next rising gate triggers: %d", runs);
    }

    g_case = "edges: CV input chosen while high";
    {
        Rig rig([] (Project &p) {
            makeEnvelopeTracks(p, 1);
            setFixed(p.track(0).envelopeTrack().sequence(0).envelope(0), indexForMs(5), Zero, indexForMs(5));
        });
        int runs = 0;
        countRuns(rig, 0, runs);
        rig.setCv(1, 4.f);
        rig.setCv(2, 4.f);
        rig.run(20);
        rig.track(0).setTriggerInput(TI::CvIn2);
        rig.run(50);
        CHECK(runs == 0, "CV 2 already high: %d", runs);
        rig.track(0).setTriggerInput(TI::CvIn3);
        rig.run(50);
        CHECK(runs == 0, "switching to CV 3, also high: %d", runs);
        rig.setCv(2, 0.f);
        rig.run(20);
        rig.setCv(2, 4.f);
        rig.run(50);
        CHECK(runs == 1, "CV 3 falls and rises: %d", runs);
    }

    g_case = "edges: source changes mode mid-Run";
    {
        Rig rig([] (Project &p) {
            makeEnvelopeTracks(p, 2);
            setFixed(p.track(0).envelopeTrack().sequence(0).envelope(0), indexForMs(100), Zero, indexForMs(100));
            p.track(1).envelopeTrack().setTriggerInput(TI::Track1);
            setFixed(p.track(1).envelopeTrack().sequence(0).envelope(0), indexForMs(5), Zero, indexForMs(5));
        });
        int runs = 0;
        countRuns(rig, 1, runs);
        rig.env(0).trigger();
        rig.run(50);
        CHECK(runs == 1, "T1 started: T2 triggered once: %d", runs);
        rig.project().setTrackMode(0, Track::TrackMode::Curve);
        rig.run(100);
        rig.project().setTrackMode(0, Track::TrackMode::Envelope);
        rig.run(100);
        CHECK(runs == 1, "mode switches of the source give no Trigger: %d", runs);
        rig.env(0).trigger();
        rig.run(50);
        CHECK(runs == 2, "the new Envelope engine triggers T2: %d", runs);
    }

    g_case = "edges: listener changes mode while the source is high";
    {
        Rig rig([] (Project &p) {
            makeEnvelopeTracks(p, 2);
            setFixed(p.track(0).envelopeTrack().sequence(0).envelope(0), indexForMs(200), Zero, indexForMs(200));
        });
        rig.env(0).trigger();
        rig.run(20);
        rig.project().setTrackMode(1, Track::TrackMode::Note);
        rig.run(20);
        rig.project().setTrackMode(1, Track::TrackMode::Envelope);
        rig.track(1).setTriggerInput(TI::Track1);
        setFixed(rig.envelope(1, 0), indexForMs(5), Zero, indexForMs(5));
        rig.run(2);
        uint32_t started = rig.env(1).runsStarted();
        rig.run(100);
        CHECK(started == 0 && rig.env(1).runsStarted() == 0, "new listener engine waits for the gate to fall");
    }

    g_case = "edges: muted Note track with fill";
    {
        Rig rig([] (Project &p) {
            p.setTrackMode(1, Track::TrackMode::Envelope);
            auto &sequence = p.track(0).noteTrack().sequence(0);
            sequence.clear();
            for (int s = 0; s < 16; s += 4) sequence.step(s).setGate(true);
            p.track(1).envelopeTrack().setTriggerInput(TI::Track1);
            setFixed(p.track(1).envelopeTrack().sequence(0).envelope(0), indexForMs(10), Zero, indexForMs(10));
        });
        rig.project().playState().toggleMuteTrack(0);
        rig.run(5);
        int runs = 0;
        countRuns(rig, 1, runs);
        rig.engine().clockStart();
        rig.run(2000 - 50);
        CHECK(!rig.gateJack(0), "muted Note gate jack low");
        CHECK(runs == 4, "muted Note track still triggers: %d", runs);
    }

    g_case = "edges: corrupt bytes";
    {
        Rig rig([] (Project &p) { makeEnvelopeTracks(p, 3); });
        auto &track = rig.track(2); // track index 2: T3
        for (int byte : { 4, 9, 200, 255 }) {
            readPatchedTrack(track, ProjectVersion::Version32, 9, uint8_t(byte));
            CHECK(track.pulseEvents() == bit(Event::End), "v32 pulse byte %d: End (got %d)", byte, track.pulseEvents());
        }
        readPatchedTrack(track, ProjectVersion::Latest, 9, 0xff);
        CHECK(track.pulseEvents() == EnvelopeTrack::AllPulseEvents, "pulse byte 0xff masked: %d", track.pulseEvents());
        readPatchedTrack(track, ProjectVersion::Latest, 4, uint8_t(int(TI::Track3)));
        CHECK(track.triggerInput() == TI::None, "a file with T3 listening to itself loads as None: %d", int(track.triggerInput()));
        readPatchedTrack(track, ProjectVersion::Latest, 4, 200);
        CHECK(track.triggerInput() < TI::Last, "out-of-range trigger input clamped: %d", int(track.triggerInput()));
        readPatchedTrack(track, ProjectVersion::Latest, 8, 77);
        CHECK(int(track.gateMode()) < int(EnvelopeTrack::GateMode::Last), "gate mode clamped");
    }
}

// PlayState::SnapshotPatternIndex is private; it is the pattern after the last one
static constexpr int SnapshotPattern = CONFIG_PATTERN_COUNT;

static void testPatternCopyAndSnapshot() {
    g_case = "pattern copy";
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 1);
        setFixed(p.track(0).envelopeTrack().sequence(0).envelope(0), indexForMs(100), Zero, indexForMs(100));
    });
    rig.project().track(0).copyPattern(0, 1);
    CHECK(rig.envelope(0, 0, 1).rise().fixedIndex() == indexForMs(100), "copyPattern copies the envelopes");

    g_case = "snapshot";
    auto &playState = rig.project().playState();
    playState.createSnapshot();
    rig.run(1);
    CHECK(rig.envelope(0, 0, SnapshotPattern).rise().fixedIndex() == indexForMs(100), "snapshot pattern holds a copy");
    rig.env(0).trigger();
    rig.run(1);
    CHECK(rig.env(0).runDeclaredMs() == uint32_t(EnvelopeTrack::lengthIndexToMs(indexForMs(100))), "snapshot plays the copied envelope: %u ms", rig.env(0).runDeclaredMs());

    // the Track page edits the pattern the engine plays, also once a snapshot is active
    EnvelopeSequenceListModel listModel;
    listModel.setTrack(rig.track(0));
    listModel.setProject(rig.project());
    listModel.edit(EnvelopeSequenceListModel::RiseLength, 1, 1, true); // Rise +1 fine step
    CHECK(rig.envelope(0, 0, SnapshotPattern).rise().fixedIndex() == indexForMs(100) + 1, "edit goes to the snapshot");
    CHECK(rig.envelope(0, 0, 0).rise().fixedIndex() == indexForMs(100), "pattern 1 untouched");
    playState.revertSnapshot();
    rig.run(1);
    CHECK(rig.envelope(0, 0, 0).rise().fixedIndex() == indexForMs(100), "revert leaves pattern 1 as it was");
}

static void testSampledLengthAndTimeScale() {
    g_case = "sampled length";
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 1);
        auto &e = p.track(0).envelopeTrack().sequence(0).envelope(0);
        e.rise().setSource(3); // CV IN 3
        e.rise().setMinIndex(Ms1);
        e.rise().setMaxIndex(S1);
    });
    auto riseMs = [&] (float volts) {
        rig.setCv(2, volts);
        rig.run(1);
        rig.env(0).trigger();
        uint32_t declared = rig.env(0).runDeclaredMs();
        rig.engine().clockReset();
        rig.run(1);
        return declared;
    };
    CHECK(riseMs(-5.f) == 1, "-5 V -> min: %u", riseMs(-5.f));
    CHECK(riseMs(5.f) == 1000, "+5 V -> max: %u", riseMs(5.f));
    CHECK(riseMs(0.f) == 32, "0 V -> geometric middle: %u", riseMs(0.f));
    CHECK(riseMs(9.f) == 1000, "clamped above +5 V: %u", riseMs(9.f));

    g_case = "time scale";
    rig.track(0).setTimeScaleIndex(100);
    CHECK(riseMs(5.f) == 10000, "x10: %u", riseMs(5.f));
    rig.track(0).setTimeScaleIndex(0);
    CHECK(riseMs(-5.f) == 1, "x0.1 clamps to 1 ms: %u", riseMs(-5.f));
    CHECK(riseMs(5.f) == 100, "x0.1: %u", riseMs(5.f));
}

static void testMute() {
    g_case = "mute";
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 2);
        auto &e = p.track(0).envelopeTrack().sequence(0).envelope(0);
        e.setLevelLow(-3000);
        e.setChance(Event::Start, 16);
        e.setTargets(Event::Start, 1 << 1);
    });
    rig.project().playState().muteTrack(0);
    rig.run(2);
    rig.env(0).trigger();
    rig.run(500);
    CHECK(rig.env(0).runActive(), "muted track still runs");
    CHECK(rig.env(1).runsStarted() == 1, "muted track still fires Events");
    CHECK(near(rig.cv(0), -3.f), "muted CV holds at low: %f", rig.cv(0));
    CHECK(!rig.gate(0), "muted gate low");
}

//----------------------------------------
// Save and load
//----------------------------------------

static void testSaveLoad() {
    g_case = "save and load";
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 2);
        p.setTrackMode(2, Track::TrackMode::Curve);
        p.setTrackMode(3, Track::TrackMode::MidiCv);
        auto &track = p.track(1).envelopeTrack();
        track.setTriggerInput(EnvelopeTrack::TriggerInput::CvIn4);
        track.setTriggerThreshold(-2340);
        track.setAutoStart(true);
        track.setGateMode(EnvelopeTrack::GateMode::Pulse);
        track.setPulseEvents((1 << int(Event::Release)) | (1 << int(Event::Start)));
        track.setTimeScaleIndex(73);
        track.setEventBias(-42);
        for (int pattern = 0; pattern < CONFIG_PATTERN_COUNT; ++pattern) {
            auto &seq = track.sequence(pattern);
            seq.setEnvelopeCount(1 + pattern % 4);
            seq.setPlayOrder(pattern % 2 ? EnvelopeTrack::PlayOrder::Random : EnvelopeTrack::PlayOrder::InOrder);
            for (int i = 0; i < EnvelopeTrack::MaxEnvelopes; ++i) {
                auto &e = seq.envelope(i);
                int k = pattern * 4 + i;
                e.rise().setFixedIndex(k * 7 % 1024);
                e.top().setSource(1 + k % 4);
                e.top().setMinIndex(k * 3);
                e.top().setMaxIndex(1000 - k);
                e.fall().setFixedIndex(k * 11 % 1024);
                e.setRiseResponse(EnvelopeTrack::Response(k % 3));
                e.setFallResponse(EnvelopeTrack::Response((k + 1) % 3));
                e.setLevelLow(-4000 + k * 10);
                e.setLevelHigh(4000 - k * 10);
                for (int ev = 0; ev < EnvelopeTrack::EventCount; ++ev) {
                    e.setChance(Event(ev), (k + ev) % 17);
                    e.setTargets(Event(ev), uint8_t(k * 37 + ev));
                }
            }
        }
        auto &route = p.routing().route(0);
        route.setTarget(Routing::Target::TimeScale);
        route.setTracks(0x1);
        route.setSource(Routing::Source::CvIn1);
        auto &route2 = p.routing().route(1);
        route2.setTarget(Routing::Target::EventBias);
        route2.setTracks(0x1);
        route2.setSource(Routing::Source::CvIn2);
    });

    auto data = writeProject(rig.project());
    std::unique_ptr<Project> loaded(new Project());
    CHECK(readProject(*loaded, data), "project reads back (checksum)");
    auto data2 = writeProject(*loaded);
    CHECK(data == data2, "re-saved project is byte-identical (%zu vs %zu bytes)", data.size(), data2.size());

    CHECK(loaded->track(0).trackMode() == Track::TrackMode::Envelope, "track 1 mode");
    CHECK(loaded->track(2).trackMode() == Track::TrackMode::Curve, "track 3 mode");
    CHECK(loaded->track(3).trackMode() == Track::TrackMode::MidiCv, "track 4 mode");
    const auto &track = loaded->track(1).envelopeTrack();
    CHECK(track.triggerInput() == EnvelopeTrack::TriggerInput::CvIn4, "trigger input");
    CHECK(track.triggerThreshold() == -2340, "threshold");
    CHECK(track.autoStart(), "auto start");
    CHECK(track.gateMode() == EnvelopeTrack::GateMode::Pulse, "gate mode");
    CHECK(track.pulseEvents() == ((1 << int(Event::Release)) | (1 << int(Event::Start))), "pulse events");
    CHECK(track.timeScaleIndex() == 73, "time scale");
    CHECK(track.eventBias() == -42, "event bias");
    const auto &e = track.sequence(5).envelope(2);
    int k = 5 * 4 + 2;
    CHECK(e.rise().fixedIndex() == k * 7 % 1024 && e.top().source() == 1 + k % 4 && e.top().minIndex() == k * 3 &&
        e.top().maxIndex() == 1000 - k && e.fall().fixedIndex() == k * 11 % 1024, "segments");
    CHECK(e.levelLow() == -4000 + k * 10 && e.levelHigh() == 4000 - k * 10, "levels");
    CHECK(e.chance(Event::Peak) == (k + 1) % 17 && e.targets(Event::End) == uint8_t(k * 37 + 3), "events");
    CHECK(loaded->routing().route(0).target() == Routing::Target::TimeScale, "route target TimeScale");
    CHECK(loaded->routing().route(1).target() == Routing::Target::EventBias, "route target EventBias");

    // a stock-only project still round-trips byte for byte
    g_case = "stock project";
    Rig stock([] (Project &p) {
        p.setTrackMode(1, Track::TrackMode::Curve);
        p.setTrackMode(2, Track::TrackMode::MidiCv);
        p.track(0).noteTrack().sequence(0).step(3).setGate(true);
        p.routing().route(0).setTarget(Routing::Target::Rotate);
    });
    auto stockData = writeProject(stock.project());
    std::unique_ptr<Project> stockLoaded(new Project());
    CHECK(readProject(*stockLoaded, stockData), "stock project reads back");
    CHECK(writeProject(*stockLoaded) == stockData, "stock project round-trips");

    std::printf("  sizeof(Track) = %zu, sizeof(EnvelopeTrack) = %zu, sizeof(NoteTrack) = %zu, sizeof(EnvelopeTrackEngine) = %zu\n",
        sizeof(Track), sizeof(EnvelopeTrack), sizeof(NoteTrack), sizeof(EnvelopeTrackEngine));
}

static void testRouting() {
    g_case = "routing";
    Rig rig([] (Project &p) {
        makeEnvelopeTracks(p, 1);
        p.setTrackMode(1, Track::TrackMode::Curve);
        auto &route = p.routing().route(0);
        route.setTarget(Routing::Target::TimeScale);
        route.setTracks(0x3);
        route.setSource(Routing::Source::CvIn1);
        auto &route2 = p.routing().route(1);
        route2.setTarget(Routing::Target::EventBias);
        route2.setTracks(0x1);
        route2.setSource(Routing::Source::CvIn2);
    });
    rig.setCv(0, 5.f);
    rig.setCv(1, -5.f);
    rig.run(5);
    CHECK(rig.track(0).timeScaleIndex() == 100, "CV +5 V routes Time Scale to max: %d", rig.track(0).timeScaleIndex());
    CHECK(rig.track(0).eventBias() == -100, "CV -5 V routes Event Bias to min: %d", rig.track(0).eventBias());
    rig.setCv(0, 0.f);
    rig.run(5);
    CHECK(std::abs(rig.track(0).timeScaleIndex() - 50) <= 1, "CV 0 V routes Time Scale to x1: %d", rig.track(0).timeScaleIndex());
}

//----------------------------------------
// Chain soak (done-when item 1)
//----------------------------------------

struct SoakResult {
    bool ok = true;
    uint32_t runs[4] = { 0, 0, 0, 0 };
};

static void configureChain(Project &p) {
    makeEnvelopeTracks(p, 4);
    auto env = [&] (int t, int i) -> EnvelopeTrack::Envelope & { return p.track(t).envelopeTrack().sequence(0).envelope(i); };
    const uint8_t T1 = 1 << 0, T2 = 1 << 1, T3 = 1 << 2, T4 = 1 << 3;
    const int ms3 = indexForMs(3), s60 = indexForMs(60000), ms400 = indexForMs(400), s5 = indexForMs(5000);

    for (int t = 0; t < 4; ++t) {
        auto &seq = p.track(t).envelopeTrack().sequence(0);
        seq.setEnvelopeCount(2);
        seq.setPlayOrder(t % 2 ? EnvelopeTrack::PlayOrder::Random : EnvelopeTrack::PlayOrder::InOrder);
        p.track(t).envelopeTrack().setGateMode(EnvelopeTrack::GateMode(t % 3));
    }

    // T1: fast envelope and a slow one; Start -> {2,3}, End -> {1} (self-loop keeps the web alive)
    setFixed(env(0, 0), ms3, Zero, ms3);
    setFixed(env(0, 1), ms400, ms3, s5);
    for (int i = 0; i < 2; ++i) {
        env(0, i).setChance(Event::Start, 6);  env(0, i).setTargets(Event::Start, T2 | T3);
        env(0, i).setChance(Event::End, 16);   env(0, i).setTargets(Event::End, T1);
    }
    env(0, 1).fall().setSource(1); // Sampled from CV IN 1
    env(0, 1).fall().setMinIndex(ms3);
    env(0, 1).fall().setMaxIndex(s5);

    // T2: Start -> {3,4}, Peak -> {1}
    setFixed(env(1, 0), ms3, ms3, ms400);
    setFixed(env(1, 1), s60, Zero, ms3);
    for (int i = 0; i < 2; ++i) {
        env(1, i).setChance(Event::Start, 8); env(1, i).setTargets(Event::Start, T3 | T4);
        env(1, i).setChance(Event::Peak, 10); env(1, i).setTargets(Event::Peak, T1);
    }
    env(1, 0).top().setSource(2);
    env(1, 0).top().setMinIndex(Ms1);
    env(1, 0).top().setMaxIndex(s60);

    // T3: Release -> {4}, End -> {2}
    setFixed(env(2, 0), ms400, Zero, ms3);
    setFixed(env(2, 1), ms3, s60, s60);
    for (int i = 0; i < 2; ++i) {
        env(2, i).setChance(Event::Release, 12); env(2, i).setTargets(Event::Release, T4);
        env(2, i).setChance(Event::End, 9);      env(2, i).setTargets(Event::End, T2);
    }
    env(2, 0).rise().setSource(3);
    env(2, 0).rise().setMinIndex(Ms1);
    env(2, 0).rise().setMaxIndex(s5);

    // T4: Start -> {1,2}, End -> {3}
    setFixed(env(3, 0), ms3, ms3, ms3);
    setFixed(env(3, 1), s5, ms400, s60);
    for (int i = 0; i < 2; ++i) {
        env(3, i).setChance(Event::Start, 7); env(3, i).setTargets(Event::Start, T1 | T2);
        env(3, i).setChance(Event::End, 12);  env(3, i).setTargets(Event::End, T3);
    }
    env(3, 1).fall().setSource(4);
    env(3, 1).fall().setMinIndex(ms3);
    env(3, 1).fall().setMaxIndex(s60);

    p.track(0).envelopeTrack().setAutoStart(true);
    p.track(2).envelopeTrack().setEventBias(10);
}

static SoakResult soak(uint32_t seed, uint32_t seconds) {
    SoakResult result;
    g_case = "chain soak";
    Rig rig(configureChain);
    for (int t = 0; t < 4; ++t) {
        rig.env(t).setRng(seed * 0x9E3779B1u + t);
    }

    int failuresBefore = g_failures;
    uint32_t pass = 0;
    rig.onPass([&] () {
        ++pass;
        // slow "Sloth" CVs on all four inputs feed the Sampled lengths
        if (pass % 50 == 0) {
            for (int c = 0; c < 4; ++c) {
                rig.setCv(c, 5.f * std::sin(pass * 0.0001f * (c + 1) + c));
            }
        }
        if (g_failures - failuresBefore > 5) {
            return; // stop the flood; the result is already a failure
        }
        for (int t = 0; t < 4; ++t) {
            auto &e = rig.env(t);
            uint32_t started = e.runsStarted(), ended = e.endsFired();
            // no doubled Runs: every start is matched by an End, except the one Run in progress
            CHECK(started - ended == (e.runActive() ? 1u : 0u),
                "seed %u track %d pass %u: started %u ended %u active %d", seed, t + 1, pass, started, ended, e.runActive());
            // no stuck Runs: a Run never outlives the Segments it has begun
            if (e.runActive()) {
                CHECK(e.runElapsedMs() <= e.runDeclaredMs() + 1,
                    "seed %u track %d pass %u: elapsed %u declared %u", seed, t + 1, pass, e.runElapsedMs(), e.runDeclaredMs());
            }
        }
    });

    for (uint32_t s = 0; s < seconds; ++s) {
        rig.run(1000);
    }
    rig.onPass(nullptr);

    // the slow envelopes last minutes, so the "> 10 Runs" bar applies to long soaks only
    for (int t = 0; t < 4; ++t) {
        result.runs[t] = rig.env(t).runsStarted();
        if (seconds >= 600) {
            CHECK(result.runs[t] > 10, "seed %u track %d: only %u runs in %u s", seed, t + 1, result.runs[t], seconds);
        }
    }
    result.ok = g_failures == failuresBefore;
    return result;
}

//----------------------------------------
// Main
//----------------------------------------

int main(int argc, char *argv[]) {
    uint32_t seconds = 3600;
    bool singleSeed = false;
    uint32_t seed = 0;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--seconds") && i + 1 < argc) {
            seconds = std::strtoul(argv[++i], nullptr, 0);
        } else if (!std::strcmp(argv[i], "--seed") && i + 1 < argc) {
            singleSeed = true;
            seed = std::strtoul(argv[++i], nullptr, 0);
        }
    }

    std::printf("Envelope Track behavior checks\n");
    testLengthScale();
    testRunTiming();
    testIgnoreTriggerDuringRun();
    testEndLoopsOwnTrack();
    testTopSegmentAndGates();
    testInOrderAndPatterns();
    testSnapshot();
    testTransport();
    testSeeding();
    testChanceAndBias();
    testSameInstantChain();
    testTriggerInput();
    testTriggerAtRunEnd();
    testLatePassNoDrift();
    testThresholdFloor();
    testPatternCopyAndSnapshot();
    testResetWithModeSwitch();
    testPulseEvents();
    testTrackGateTrigger();
    testTriggerEdges();
    testSampledLengthAndTimeScale();
    testMute();
    testRouting();
    testSaveLoad();
    std::printf("  %s\n", g_failures ? "FAILED" : "passed");

    std::vector<uint32_t> seeds = { 1, 2, 3, 7, 13, 42, 99, 1234, 65535, 0xDEADBEEF };
    if (singleSeed) {
        seeds = { seed };
    }

    std::printf("Chain soak: %zu seeds x %u simulated s\n", seeds.size(), seconds);
    for (auto s : seeds) {
        auto t0 = std::chrono::steady_clock::now();
        auto result = soak(s, seconds);
        double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("  seed %-10u %s  runs %6u %6u %6u %6u  (%.1f s wall)\n", s, result.ok ? "ok  " : "FAIL",
            result.runs[0], result.runs[1], result.runs[2], result.runs[3], wall);
        std::fflush(stdout);
    }

    std::printf("%s (%d failures)\n", g_failures ? "FAILED" : "PASSED", g_failures);
    return g_failures ? 1 : 0;
}
