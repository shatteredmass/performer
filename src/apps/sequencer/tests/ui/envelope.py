import testframework as tf

TrackMode = tf.sequencer.Track.TrackMode
EnvelopeTrack = tf.sequencer.EnvelopeTrack
Event = EnvelopeTrack.Event
TI = EnvelopeTrack.TriggerInput

LCD_W, LCD_H = 256, 64


def step_led(step):
    # MatrixMap::fromStep
    return 8 + step if step < 8 else step - 8


class EnvelopeUiTest(tf.UiTest):
    """Drives the Envelope Track pages through real key presses on the simulated front panel."""

    def setUp(self):
        super().setUp()
        self.c = self.controller
        self.p = self.env.sequencer.model.project
        self.sim = self.env.simulator
        self.p.setTrackMode(0, TrackMode.Envelope)
        self.c.wait(50)

    def tearDown(self):
        # these hold the environment alive; the next test can only boot once it is gone
        self.c = self.p = self.sim = None
        super().tearDown()

    # helpers

    def track(self, index=0):
        return self.p.tracks[index].envelopeTrack

    def envelope(self, index, pattern=0, track=0):
        return self.track(track).sequences[pattern].envelopes[index]

    def sequence(self, pattern=0, track=0):
        return self.track(track).sequences[pattern]

    def steps(self):
        self.c.selectPage("steps").wait(50)
        return self.c

    def hold(self, button, turns):
        self.c.down(button).wait(10).rotateEncoder(turns).up(button).wait(10)
        return self.c

    def lcd_region(self, x0, y0, x1, y1):
        data = self.sim.lcd()
        return [data[y * LCD_W + x] for y in range(y0, y1) for x in range(x0, x1)]

    def led(self, step):
        return self.sim.led(step_led(step))

    # tests

    def test_page_draws(self):
        self.steps()
        plot = self.lcd_region(28, 12, 200, 44)
        self.assertGreater(sum(1 for v in plot if v > 0), 100, "the envelope is drawn")

    def test_hold_rise_and_turn_edits_length(self):
        self.steps()
        before = self.envelope(0).rise.fixedIndex
        self.hold("f1", 1)
        self.assertGreater(self.envelope(0).rise.fixedIndex, before, "hold F1 + turn: longer Rise")
        # holding and turning must not cycle the layer: the plain encoder still edits the length
        mid = self.envelope(0).rise.fixedIndex
        self.c.rotateEncoder(-1)
        self.assertLess(self.envelope(0).rise.fixedIndex, mid, "still on the Rise length")
        self.assertEqual(self.envelope(0).riseResponse, EnvelopeTrack.Response.Lin, "curve untouched")

    def test_fine_step_with_shift(self):
        self.steps()
        before = self.envelope(0).fall.fixedIndex
        self.c.down("f3").wait(10).up("f3").wait(10)  # FALL layer (another group: no cycle)
        self.c.down("shift").wait(10).rotateEncoder(1).up("shift").wait(10)
        coarse_before = self.envelope(0).fall.fixedIndex
        self.assertEqual(coarse_before - before, 1, "shift: one fine step")
        self.c.rotateEncoder(1)
        self.assertEqual(self.envelope(0).fall.fixedIndex - coarse_before, 5, "plain: one coarse step")

    def test_tap_cycles_curve_and_source_then_max(self):
        self.steps()
        self.c.press("f1")  # RISE -> RISE CURVE
        self.c.rotateEncoder(1)
        self.assertNotEqual(self.envelope(0).riseResponse, EnvelopeTrack.Response.Lin, "curve edited")
        self.c.press("f1")  # -> RISE SOURCE
        self.c.rotateEncoder(1)
        self.assertEqual(self.envelope(0).rise.source, 1, "Rise sampled from CV 1")
        before_max = self.envelope(0).rise.maxIndex
        before_min = self.envelope(0).rise.minIndex
        self.hold("f1", -1)
        self.assertLess(self.envelope(0).rise.maxIndex, before_max, "hold F1 on a Sampled Rise edits Max")
        self.assertEqual(self.envelope(0).rise.minIndex, before_min, "and not Min")
        self.c.press("f1")  # -> RISE (length: Min when Sampled)
        self.c.rotateEncoder(1)
        self.assertGreater(self.envelope(0).rise.minIndex, before_min, "Rise layer edits Min when Sampled")
        # SHIFT + F1 jumps back to the base layer from anywhere in the group
        self.c.press("f1")  # -> RISE CURVE
        self.c.down("shift").wait(10).press("f1").up("shift").wait(10)
        response = self.envelope(0).riseResponse
        self.c.rotateEncoder(1)
        self.assertEqual(self.envelope(0).riseResponse, response, "SHIFT+F1: back on the length")

    def test_top_from_zero(self):
        self.steps()
        self.assertEqual(EnvelopeTrack.lengthIndexToMs(self.envelope(0).top.fixedIndex), 0, "starts at 0")
        self.c.press("f2").rotateEncoder(1)
        self.assertGreater(EnvelopeTrack.lengthIndexToMs(self.envelope(0).top.fixedIndex), 0, "Top grows from 0")
        self.c.rotateEncoder(-30)
        self.assertEqual(EnvelopeTrack.lengthIndexToMs(self.envelope(0).top.fixedIndex), 0, "and back to 0")

    def test_levels(self):
        self.steps()
        e = self.envelope(0)
        self.c.press("f4")  # LOW
        self.c.rotateEncoder(3)
        self.assertEqual(e.levelLow, 300, "Low +300 mV")
        self.assertEqual(e.levelHigh, 5000, "High untouched")
        self.c.press("f4")  # HIGH
        self.c.rotateEncoder(-2)
        self.assertEqual(e.levelHigh, 4800, "High -200 mV")
        self.hold("f4", -1)
        self.assertEqual((e.levelLow, e.levelHigh), (200, 4700), "hold F4: both move")
        self.hold("f4", -50)
        self.assertGreaterEqual(e.levelLow, -5000, "clamped at -5 V")
        self.assertLess(e.levelLow, e.levelHigh, "Low stays below High")

    def test_select_and_multi_edit(self):
        self.sequence().envelopeCount = 4
        self.steps()
        self.c.press("step3")
        self.assertEqual(self.p.selectedEnvelopeIndex, 2, "step 3 selects Envelope 3")
        self.c.down("step3").wait(10).press("step1").up("step3").wait(10)
        before = [self.envelope(i).rise.fixedIndex for i in range(4)]
        self.c.rotateEncoder(1)
        after = [self.envelope(i).rise.fixedIndex for i in range(4)]
        self.assertGreater(after[0], before[0], "Envelope 1 edited")
        self.assertGreater(after[2], before[2], "Envelope 3 edited")
        self.assertEqual((after[1], after[3]), (before[1], before[3]), "2 and 4 untouched")
        self.assertEqual(self.led(0), (True, True), "selected: yellow")
        self.assertEqual(self.led(2), (True, True), "selected: yellow")
        self.assertEqual(self.led(1), (False, True), "in use: green")
        # a plain press selects one again
        self.c.press("step2")
        before = [self.envelope(i).rise.fixedIndex for i in range(4)]
        self.c.rotateEncoder(1)
        after = [self.envelope(i).rise.fixedIndex for i in range(4)]
        self.assertEqual([a - b > 0 for a, b in zip(after, before)], [False, True, False, False], "only Envelope 2")

    def test_prev_next(self):
        self.steps()
        self.c.press("next").press("next")
        self.assertEqual(self.p.selectedEnvelopeIndex, 2)
        self.c.press("next").press("next").press("next")
        self.assertEqual(self.p.selectedEnvelopeIndex, 3, "stops at 4")
        self.c.press("prev").press("prev").press("prev").press("prev").press("prev")
        self.assertEqual(self.p.selectedEnvelopeIndex, 0, "stops at 1")

    def test_event_layer(self):
        self.sequence().envelopeCount = 2
        self.steps()
        t = self.track()
        t.pulseEvents = 0
        self.c.press("f5")  # START
        self.c.press("step5").press("step7")
        self.assertEqual(t.pulseEvents, (1 << int(Event.Start)) | (1 << int(Event.Release)), "pulse on Start and Release")
        self.c.press("step5")
        self.assertEqual(t.pulseEvents, 1 << int(Event.Release), "Start toggled off")
        self.c.wait(50)
        self.assertEqual(self.led(6), (False, True), "step 7 lit: pulse on Release")
        self.assertEqual(self.led(4), (True, False), "step 5 red: the shown Event")
        # targets for both selected Envelopes
        self.c.down("step1").wait(10).press("step2").up("step1").wait(10)
        self.c.press("step10").press("step16")
        for i in range(2):
            self.assertEqual(self.envelope(i).targets(Event.Start), (1 << 1) | (1 << 7), "Envelope %d targets T2, T8" % (i + 1))
        self.c.wait(50)
        self.assertEqual(self.led(9), (False, True), "step 10 lit")
        # chance by encoder; cycle to PEAK
        self.c.rotateEncoder(5)
        self.assertGreater(self.envelope(0).chance(Event.Start), 0, "chance edited")
        self.assertEqual(self.envelope(0).chance(Event.Start), self.envelope(1).chance(Event.Start), "on both")
        self.c.press("f5")  # PEAK
        self.c.press("step9")
        self.assertEqual(self.envelope(0).targets(Event.Peak), 1, "PEAK targets T1")
        self.assertEqual(self.envelope(0).targets(Event.Start), (1 << 1) | (1 << 7), "START unchanged")

    def test_targets_follow_the_shown_envelope(self):
        self.sequence().envelopeCount = 2
        self.steps()
        self.envelope(0).setTargets(Event.Start, 0)
        self.envelope(1).setTargets(Event.Start, 1 << 3)
        self.c.press("f5")
        self.c.down("step1").wait(10).press("step2").up("step1").wait(10)
        # Envelope 2 is shown (primary); T4 is on there, so pressing turns it off on both
        self.c.press("step12")
        self.assertEqual((self.envelope(0).targets(Event.Start), self.envelope(1).targets(Event.Start)), (0, 0))

    def test_quick_edit_count(self):
        self.steps()
        self.c.down("page").wait(10).down("step9").wait(10).rotateEncoder(2).up("step9").up("page").wait(50)
        self.assertEqual(self.sequence().envelopeCount, 3, "PAGE + step 9: Envelope Count")

    def test_context_init(self):
        self.steps()
        self.hold("f1", 10)
        self.assertNotEqual(self.envelope(0).rise.fixedIndex, self.envelope(1).rise.fixedIndex)
        # the context menu stays open while PAGE + SHIFT are held
        self.c.down("page").wait(10).down("shift").wait(50)
        self.c.press("f1").up("shift").up("page").wait(100)  # INIT
        self.assertEqual(self.envelope(0).rise.fixedIndex, self.envelope(1).rise.fixedIndex, "INIT resets")

    def test_mode_switch_and_track_switch_on_page(self):
        self.steps()
        # on the unit, modes change on the Layout page (a mode change on the Envelope page trips the
        # stock Note page, whose engine isn't swapped yet)
        self.c.selectPage("layout").wait(50)
        self.p.setTrackMode(0, TrackMode.Note)
        self.c.wait(100)
        self.p.setTrackMode(0, TrackMode.Envelope)
        self.c.wait(100)
        self.steps()
        self.c.press("f1").rotateEncoder(1)
        self.c.press("track2").wait(50)  # a Note track
        self.c.rotateEncoder(1).press("f5").press("step5")
        self.c.press("track1").wait(50)
        self.c.press("f5").press("step5").wait(50)
        self.assertTrue(self.track().pulseEvents & 1, "back on the Envelope page")

    def test_pattern_switch(self):
        self.steps()
        self.p.selectedPatternIndex = 3
        self.c.wait(50)
        self.hold("f1", 2)
        self.assertNotEqual(self.envelope(0, 3).rise.fixedIndex, self.envelope(0, 0).rise.fixedIndex, "edits the selected pattern")

    def test_playhead_led(self):
        self.sequence().envelopeCount = 2
        self.steps()
        self.c.press("step2")
        self.env.sequencer.engine.envelopeTrackEngine(0).trigger()
        self.c.wait(100)
        self.assertEqual(self.led(0)[0], True, "Envelope 1 playing: red")
        self.assertEqual(self.led(0)[1], False, "playing, not selected: no green")

    def test_sequence_page(self):
        self.c.selectPage("sequence").wait(50)
        self.c.encoder().rotateEncoder(1).encoder()
        self.assertEqual(self.sequence().envelopeCount, 2, "first row: Envelope Count")

    def test_track_page_trigger_input(self):
        self.p.setTrackMode(1, TrackMode.Envelope)
        self.c.press("track2").wait(50)
        self.c.selectPage("track").wait(50)
        t = self.track(1)
        self.c.encoder()
        seen = []
        for i in range(14):
            self.c.rotateEncoder(1)
            seen.append(int(t.triggerInput))
        self.c.encoder()
        self.assertNotIn(int(TI.Track2), seen, "T2 never listens to itself")
        self.assertIn(int(TI.Track1), seen)
        self.assertIn(int(TI.Track8), seen)
        self.assertEqual(seen[-1], int(TI.Track8), "ends at T8")
        # Threshold shows only for a CV input: with T8 the second row is Auto Start
        self.c.rotateEncoder(1).encoder().rotateEncoder(1).encoder()
        self.assertTrue(t.autoStart, "no Threshold row for a track gate")
        t.autoStart = False
        t.triggerInput = TI.CvIn1
        threshold = t.triggerThreshold
        self.c.encoder().rotateEncoder(1).encoder()
        self.assertNotEqual(t.triggerThreshold, threshold, "Threshold row for a CV input")
        self.assertFalse(t.autoStart)

    def test_midi_cv_source(self):
        # T3 a MIDI/CV track, T1 listens to its gate: each MIDI note starts a Run, mute or not
        self.c.selectPage("layout").wait(20)
        self.p.setTrackMode(2, TrackMode.MidiCv)
        self.c.wait(50)
        t = self.track(0)
        t.triggerInput = TI.Track3
        e = self.envelope(0)
        for s in (e.rise, e.fall):
            s.setFixedIndex(0)
        self.c.wait(20)  # the listener sees the source low before the first note
        engine = self.env.sequencer.engine.envelopeTrackEngine(0)
        MidiMessage = tf.core.MidiMessage
        runs = engine.runsStarted
        for i in range(3):
            self.sim.sendMidi(0, MidiMessage.makeNoteOn(0, 60 + i))
            self.c.wait(30)
            self.sim.sendMidi(0, MidiMessage.makeNoteOff(0, 60 + i))
            self.c.wait(30)
            self.assertEqual(engine.runsStarted - runs, i + 1, "note %d" % (i + 1))
        self.assertEqual(engine.runsStarted - runs, 3, "three MIDI notes, three Runs")
        self.p.playState.toggleMuteTrack(2)
        self.c.wait(20)
        runs = engine.runsStarted
        self.sim.sendMidi(0, MidiMessage.makeNoteOn(0, 64))
        self.c.wait(30)
        self.sim.sendMidi(0, MidiMessage.makeNoteOff(0, 64))
        self.c.wait(30)
        self.assertEqual(engine.runsStarted - runs, 1, "muted MIDI/CV track still triggers")

    def test_note_steps_to_envelope_track(self):
        # stock NoteSequenceEditPage::exit wrote into the newly selected track's engine as if it
        # were a NoteTrackEngine; with an Envelope Track selected that corrupted its engine
        self.c.selectPage("layout").wait(20)
        self.p.setTrackMode(1, TrackMode.Note)
        self.c.wait(50)
        engine = self.env.sequencer.engine.envelopeTrackEngine(0)
        e = self.envelope(0)
        e.top.setFixedIndex(400)  # a long Run, so its state is live while we switch
        self.c.press("track2").wait(20).selectPage("steps").wait(20)
        self.c.press("step1").wait(20)  # a selected step: the Note page monitors it
        engine.trigger()
        self.c.wait(20)
        runs = engine.runsStarted
        for i in range(10):
            self.c.press("track1").wait(20).press("track2").wait(20)
        self.c.press("track1").wait(50)
        self.assertTrue(engine.runActive, "the Run survives the switches")
        self.assertEqual(engine.runsStarted, runs, "no Runs out of nowhere")
        self.assertEqual(engine.runEnvelopeIndex, 0)

    def test_system_dialog_then_track_switch(self):
        # from a UI fuzz seed: PAGE + T8 shows the System dialog; a pattern change while it is up
        # (song mode, MIDI program change, Launchpad) made TopPage re-apply its mode, already set
        # to System, so NO no longer brought the Envelope page back and a later track button left the
        # Envelope page up for a Note track
        self.c.selectPage("layout").wait(20)
        self.p.setTrackMode(1, TrackMode.Note)
        self.c.wait(50)
        self.steps()
        self.c.down("page").wait(10).press("track8").up("page").wait(50)  # the dialog
        self.p.selectedPatternIndex = 1
        self.c.wait(20)
        self.c.press("f4").wait(50)                                       # NO
        self.c.press("track2").wait(50)                                   # a Note track
        note_steps = self.p.tracks[1].noteTrack.sequences[self.p.selectedPatternIndex].steps
        gate = note_steps[4].gate
        self.c.press("step5").wait(20)
        self.assertNotEqual(note_steps[4].gate, gate, "Note STEPS page for T2")
