![Build Status](https://github.com/westlicht/performer/actions/workflows/ci.yml/badge.svg?branch=master)

# PER|FORMER

<a href="doc/sequencer.jpg"><img src="doc/sequencer.jpg"/></a>

## Overview

This repository contains the firmware for the **PER|FORMER** eurorack sequencer.

This is a fork of [westlicht/performer](https://github.com/westlicht/performer) v0.1.42. It adds two features, described below:

- **[Envelope track](#envelope-track):** a fourth track type that plays envelopes timed in seconds rather than steps. It runs without the transport, and envelopes can start each other by chance.
- **[Tonnetz mode](#tonnetz-mode):** a mode for note sequences that walks a three-note chord across a Tonnetz, changing one note per move. Moves are triggered by the sequence, a CV input or another track's gate; which transform each one applies (P, L or R) comes from the steps, chance or a CV.

Everything else works as in stock firmware, which is documented [here](https://westlicht.github.io/performer). The hardware design files are hosted in a separate repository [here](https://github.com/westlicht/performer-hardware).

### Compatibility

- **Older projects** load and play as they did on stock firmware.
- **Projects saved with this firmware** (project version 37) use the new features, so stock firmware can't read them. Keep a copy of anything you may want to take back to stock firmware.
- **Tonnetz patterns** saved by an earlier build of this firmware (versions 32–35) still load, but their step moves are reinterpreted: the old relative directions 0, + and − become the moves None, P and L. There's no faithful conversion, because back then a "+" meant a different move depending on where the walk had got to.
- **Launchpad** support is unchanged: neither feature has Launchpad controls.

Panel shortcuts below use the labels on the front panel: **Page + step 5** means hold Page and press step button 5.

## Envelope track

An Envelope track plays envelopes on its CV output: each one rises from a low level to a high level, holds, then falls. Lengths are set in time (1 ms to 1 hour), not in steps, so an envelope plays the same whatever the tempo, and it plays whether or not the transport is running.

### Setting one up

1. Open the Layout page (**Page + track 2**) and set a track's mode to **Envelope**.
2. Open the Envelope page (**Page + step 1**) to see the envelope and shape it: lengths, curves, levels, pulses and chaining. Everything about an envelope's shape is set there and nowhere else.
3. Open the Track page (**Page + step 3**) to choose how it starts: a CV input or another track's gate (**Trigger Input**), or **Auto Start**, which starts it when the project loads and on Reset.

### How a Run plays

One playthrough of an envelope is a **Run**. A Run has three segments:

| Segment | What the CV does | Length |
| --- | --- | --- |
| **Rise** | moves from the low level up to the high level | 1 ms to 1 h |
| **Top** | holds the high level | Off (no hold) or 1 ms to 1 h |
| **Fall** | moves from the high level back down to the low level | 1 ms to 1 h |

The boundaries between segments are **Events**: **Start** (the Run begins), **Peak** (Rise ends), **Release** (Top ends) and **End** (Fall ends).

- **No retriggering:** a Run always plays to the end. A trigger that arrives during a Run is ignored.
- **Settings are taken at the start:** a Run keeps the settings it started with, so editing or changing pattern affects the next Run.
- **Between Runs** the CV rests at the low level of the last envelope played.

### Starting a Run

- **Trigger Input, CV:** a CV input (CV In 1–4) starts a Run when it rises above **Threshold** (default +1.00 V). It has to fall 0.1 V below the threshold before it can trigger again.
- **Trigger Input, track gate:** **T1–T8** start a Run when that track's gate goes high. Any track mode works, the source track's mute is ignored, and a track can't pick itself. If the gate is already high when you choose it, it has to fall first.
- **Auto Start:** starts a Run when the project loads and after each transport Reset.
- **Another Envelope track's Events,** by chance (see [Chaining](#chaining-envelopes)).

### Outputs

- **CV:** the envelope. The default levels are 0 V low and +5 V high.
- **Gate**, chosen by **Gate Mode**:
  - **Busy** (default): high for the whole Run.
  - **Top:** high during the Top segment. With Top set to Off, there's no gate.
  - **Pulse:** a 10 ms pulse at each Event you turn on with steps 5–8 on the Envelope page: any set of Start, Peak, Release and End (default End).
- **Mute:** a muted Envelope track keeps running. Its gate stays low and its CV holds the low level.

An Envelope track's gate can also advance a Tonnetz walk; see [Advance](#advance-what-makes-a-move).

### Chaining envelopes

Each envelope has a **chance** (0–100% in 6.25% steps) and a set of **target tracks** for each of its four Events. When an Event happens, every target track gets its own roll of the chance; a win starts a Run on that track, if it's an idle Envelope track.

- **Self-triggering:** a track can target itself. End → own track with a 100% chance loops the envelope; a lower chance makes it repeat for a random number of times.
- **Event Bias** (−100% to +100%) is added to every chance on the track, so one knob makes the whole chain busier or quieter.
- **Timing:** triggers from one Event all start in the same millisecond, and chains between tracks also start without delay.

### Patterns

Each pattern holds its own set of 1–4 envelopes and a **Play Order**:

- **In Order:** each Run plays the next envelope, wrapping around. Changing pattern starts again from the first.
- **Random:** each Run plays one of the pattern's envelopes at random.

### Transport

- **Start and Stop** don't affect Envelope tracks.
- **Reset** stops any Run without firing End. The CV falls to the low level over 10 ms, In Order starts again from the first envelope, and Auto Start (if on) starts a new Run.

### Envelope page (Page + step 1)

Draws the selected envelope: the Rise, Top and Fall segments sized by their lengths, the low and high levels, the four Events, and a dot that follows the Run while that envelope plays.

- **Steps 1–4** select an envelope (green when in use, red while playing, yellow when selected). Hold one and press others to select several: edits then apply to all of them.
- **Left / Right** select the previous or next envelope.
- **F1 RISE, F2 TOP, F3 FALL:** press to select the segment, press again to cycle its length, curve (Rise and Fall: Lin, Exp, Log) and source (Fixed, or Sampled from CV In 1–4). Hold the key and turn to edit the length directly (or its Max when Sampled).
- **F4 LEVEL:** press to cycle Low and High (−5 V to +5 V, high never below low). Hold and turn to move both together.
- **F5 EVENT:** press to cycle Start, Peak, Release and End. The encoder sets the shown Event's **chance** (0–100% in 6.25% steps). Steps 5–8 turn the pulse on or off for each Event (red marks the shown one), and steps 9–16 toggle the shown Event's **target tracks** T1–T8.
- **Encoder:** turn to edit the shown value; push and turn, or hold Shift, for fine steps.
- **Quick edit:** **Page + step 9** sets the envelope count (1–4), **Page + step 10** the Play Order.
- **Context menu:** **INIT** resets the selected envelopes.

Lengths move in steps of about 8% per encoder click, or about 1.5% fine. A Sampled length is read from its CV input when the segment begins: −5 V gives the minimum, +5 V the maximum. It's drawn at its minimum and marked with "~".

### Sequence page (Page + step 2)

The pattern's **Envelopes** (how many, 1–4) and **Play Order**. The context menu has the usual **INIT** and **DUPL**.

### Track page settings (Page + step 3)

| Row | Range | Default | What it does |
| --- | --- | --- | --- |
| Trigger Input | None, CV In 1–4, T1–T8 | None | What starts a Run: a CV input or another track's gate |
| Threshold | −4.80 V to +5.00 V | +1.00 V | Trigger level, with 0.1 V of hysteresis. Shown only when Trigger Input is a CV input |
| Auto Start | Off, On | Off | Start a Run on project load and after Reset |
| Gate Mode | Busy, Top, Pulse | Busy | What the gate output shows |
| Time Scale | ×0.10 to ×10.00 | ×1.00 | Multiplies every length on the track. Routable |
| Event Bias | −100% to +100% | 0% | Added to every chance on the track. Routable |

- **Routing:** Time Scale and Event Bias are routing targets, so a CV or MIDI source can control them from the Routing page (**Page + track 3**).

## Tonnetz mode

A **Tonnetz** ("tone network") is a grid of notes where neighbouring notes form chords. Tonnetz mode keeps a three-note chord and moves it across the grid one note at a time, so each move changes exactly one note and the other two stay. You hear the note that moved, and the chord drifts through related harmony with smooth voice leading.

Tonnetz mode is set per pattern of a **Note track**: pattern 1 can play notes as usual while pattern 2 walks the Tonnetz. The track keeps everything else a note track does, including gates, gate length, ratchets, probability, conditions, slide, swing, mutes, fills and linking.

### Turning it on

1. On a Note track, open the Sequence page (**Page + step 2**).
2. Set **Mode** to **Tonnetz**. The Tonnetz settings appear below it.
3. Turn on some step gates and press Play. Each step that plays moves the chord and plays the note that moved.

Normal mode ignores the Tonnetz settings and step moves, and switching back to Normal plays the step notes as they were.

### The walk

There are three kinds of move:

| Move | On the Chromatic grid, from a major chord | From a minor chord |
| --- | --- | --- |
| **P** (parallel) | third down a semitone: C major → C minor | third up a semitone: C minor → C major |
| **L** (leading tone) | root down a semitone: C major → E minor | fifth up a semitone: E minor → C major |
| **R** (relative) | fifth up a whole tone: C major → A minor | root down a whole tone: A minor → C major |

You choose the move directly: each step holds **P**, **L**, **R**, **H** or **None**. A None step makes no move (the chord rests and the last note repeats); P, L and R each apply their transform; **H** sends the walk back to the **home** chord and starts over, playing the home note.

Each transform is its own opposite, so repeating a letter steps back: two P steps in a row return to where they started. There's no separate "undo" move — a repeated letter is the undo. **H** is the quick way back: wherever the walk has wandered, an H step returns it home and the walk carries on from there (the sequence keeps playing; it's not a full Reset). H works whatever the Move source is — even with Random or a CV input, an H step overrides it and goes home.

Starting on C major, steps of P, L, R, P, L, R… play D#, G#, F, A, E, G and so on. The chord never jumps; it slides one note at a time.

### Grids

- **Chromatic** (default): major and minor triads, using all 12 notes. **Start Chord** picks a major or minor start.
- **Major, Minor, Dorian, Phrygian:** keyed grids. The chord is the root, fifth and seventh (or sixth) built from that scale's notes, and every move lands on another note of the scale, so the walk never leaves the key. The start chord is the tonic's root, fifth and seventh.

**Pitch:**
- **Key:** the sequence's **Root Note** sets the key (or the project's root note, if the sequence uses Default). The sequence's **Scale** setting isn't used in Tonnetz mode; the grid sets the notes.
- **Home:** the note the walk starts from, shown as note and octave, e.g. **C4**. The note comes from Root Note; turn the encoder to change the octave (−1 to 8). Octave numbers match the Tonnetz page, where C4 is 0 V. The default C4 starts the walk at 0 V.
- **Octave and Transpose:** the track's Octave and Transpose shift the walk, and its range, on top of Home. On keyed grids, Transpose moves in scale steps, so the notes stay in key.

### Range

**Range Down** and **Range Up** limit how far the walk can wander from home, in whole octaves (0 to 9 each, default 1 and 1). They cover all three chord notes, so the extra CV jacks stay inside too.

| Range Down / Up | With Home C3, notes stay within |
| --- | --- |
| 0 / 0 | C3 up to C4: the home octave only |
| 1 / 1 (default) | C2 up to C5 |
| 0 / 2 | C3 up to C6: only upward from home |
| 9 / 9 | no limit besides −5 V to +5 V |

- **At a limit:**
  - **With Move = Random,** each pick is restricted to moves that stay inside, so the walk turns back at the limits and never stalls on repeated notes.
  - **With Steps or a CV,** a move that would leave the range is refused: nothing changes and the last note repeats.
- **The outputs' own limit:** the CV outputs cover −5 V to +5 V (C−1 to C9), and a range never extends past that. A home near either end gets a narrower range on that side.
- **Changing Home, Range, Root, Octave or Transpose** moves the whole chord by octaves into the new range. It's the same chord, just higher or lower, and the walk carries on from there.
- **Range 0 / 0 is tight:** a chord fills most of an octave, so in the home octave alone the walk has few moves, and a chord may not fit after a transpose. When it doesn't fit, its lowest note stays in the range and the top note can sit up to a few semitones above it. One octave either side gives the walk room.

### Settings (Sequence page, Page + step 2)

Rows only appear when they apply.

| Row | Range | Default | Shown when |
| --- | --- | --- | --- |
| Mode | Normal, Tonnetz | Normal | always |
| Grid | Chromatic, Major, Minor, Dorian, Phrygian | Chromatic | Tonnetz |
| Start Chord | Major, Minor | Major | Chromatic grid |
| Home | Root Note with octave −1 to 8 | C4 (0 V) | Tonnetz |
| Range Down | 0–9 octaves | 1 oct | Tonnetz |
| Range Up | 0–9 octaves | 1 oct | Tonnetz |
| Advance | Sequence, CV In 1–4, Track 1–8 | Sequence | Tonnetz |
| Move | Steps, Random, CV In 1–4, CV Out 1–8 | Steps | Tonnetz |
| Distance | 1–8 | 1 | Move = Random |
| R / L / P Weight | 0–100 % | 100 % each | Move = Random |
| CV Read | Level, Slope | Level | Move = a CV |
| Buffer | 0.0–3.1 V | 1.0 V | CV Read = Level |
| Split | −5.0 to +5.0 V | −3.0 V | CV Read = Level |

### Advance: what makes a move

- **Sequence** (default): each step that plays makes a move. All the usual step settings apply: gate, probability, conditions, gate offset, swing, fills. A ratchet makes the step's move again on every hit.
- **CV In 1–4:** each rising edge on that input makes a move. A trigger rises above 1.0 V and has to fall below 0.9 V before it can trigger again.
- **Track 1–8:** each rise of that track's gate makes a move, as if its gate output were patched into a CV input. The source track counts even when it's muted, so it can be a silent clock. An Envelope track's gate follows its Gate Mode, so Pulse gives one move per chosen Event. A track can't advance itself.

With a trigger source (CV In or Track), the walk ignores the transport:
- **Transport:** moves happen whether or not the sequencer is playing. Start and Stop don't restart the walk; only Reset and a pattern change do.
- **Gate:** the track's gate follows the trigger, high while the trigger is high.
- **Steps:** step gates, probability and conditions don't filter triggers; every trigger moves.
- **Moves:** with Move = Steps, each trigger takes the next step's move from the track's own step pointer. That pointer runs through First Step to Last Step and follows Run Mode; a None step fires its gate without moving.

### Move: which transform it applies

- **Steps** (default): each step holds a move, P, L, R, H or None. In Tonnetz mode, F4 on the Steps page (**Page + step 1**) shows the **MOVE** layer in place of notes: turn the encoder to set the selected steps (None → P → L → R → H, wrapping). New steps are None, so an untouched pattern makes no moves until you set some. An **H** step sends the walk home whatever the Move source is (see "The walk").
- **Random:** each trigger makes 1 to **Distance** moves, each a weighted pick among P, L and R; you hear the note that moved last. The **R / L / P Weight** settings bias the pick (0–100 % each, normalised by their sum; all equal by default). Distance sets how far it can jump; Range Down and Up set where it can go, and picks that would leave the range are dropped.
- **CV In 1–4, CV Out 1–8:** a voltage decides, read at each move. A CV Out source reads that output jack, so another track (a Curve track, for example) can steer the walk without a cable.
  - **Level:** the voltage picks a move by where it falls. A **Buffer** around 0 V (its width set by the Buffer setting, always centred on 0) is None, where the walk rests. The **Split** voltage divides the rest of the range: R is always the most positive zone and P the most negative, with L next to the buffer on the split's side. With the defaults (Buffer 1.0 V, Split −3.0 V) the zones, top to bottom, are R above +1 V, None between ±1 V, L from −1 to −3 V and P below −3 V. A positive split instead reads R / L / None / P from the top. If the split lands inside the buffer, the L zone disappears. The Sequence page draws a little band at the right edge showing the current layout.
  - **Slope:** rising since the last reading is P, falling is R, and no change is None. A slowly drifting LFO or a random voltage walks the chord around.

For example, you can drive the walk with no sequence at all: set Advance to CV In 1 with a clock or logic signal patched in, and Move to CV In 2 with a slow random voltage.

### Outputs

The track's own-numbered gate and CV jacks play the walk. The gate opens once per move, and the CV plays the note that moved.

To hear the whole chord, assign more CV jacks to the track on the Layout page (**Page + track 2**, CV outputs). Counting the track's jacks from the lowest up, after its own jack:

| Jack | Plays |
| --- | --- |
| Own jack (CV 1 for track 1) | the note that moved |
| Next jack | **Extra 1:** one of the other two notes |
| The jack after that | **Extra 2:** the remaining note |
| Any further jacks | the note that moved again |

- **Held notes:** an extra jack keeps its note while that note stays in the chord. Most moves change one note, so usually only one extra jack changes, which makes smooth voice leading on three oscillators. After a restart, Extra 1 takes the lower note.
- **Timing:** all the jacks change together, with the gate's timing (gate offset, swing, ratchets) and slide.
- **Without its own jack:** if a track doesn't have its own-numbered jack, its lowest jack plays the moved note.
- **Taken jacks:** a jack assigned to the Tonnetz track no longer plays its own track. That track keeps running, but its CV goes nowhere until the jack is reassigned.
- **Extra gate jacks** assigned to the track copy its gate; there's one gate per move.
- **MIDI output** (from the MIDI Output page) plays the moved note.

Starting on C major, with steps of P, L, R repeating on track 1 and CV 1–3 assigned to it:

| Move | CV 1 | CV 2 | CV 3 |
| --- | --- | --- | --- |
| 1 | D# | C | G |
| 2 | G# | C | D# |
| 3 | F | C | G# |
| 4 | A | C | F |

### Mute

A muted Tonnetz track keeps walking. Its gate stays low, and its CV follows the track's **CV Update Mode**: with Gate, the CV waits; with Always, it keeps following the walk.

### Restarts

The walk returns to the start chord when:
- **With Advance = Sequence:** playback starts, on Reset, at Reset Measure, and when the pattern changes.
- **With a trigger Advance:** only on Reset and when the pattern changes.
- **In every mode:** when the Mode, Grid or Start Chord changes.

A linked track restarts with the track it follows.

### The Tonnetz page (Page + step 5)

A live view of the selected track's walk:

- **Grid (left):** the grid around the current chord. The chord's triangle is filled, the recent path is drawn through it, and the note you hear is highlighted. The view follows the chord.
- **Notes (top right):** the chord's three notes with octaves, the heard one highlighted.
- **Plot (bottom right):** the last 19 notes plotted by pitch, with dotted lines at each C.

The page only shows the walk; there's nothing to edit there. If the selected track isn't a Note track in Tonnetz mode, it says so.

### Ignored in Tonnetz mode

- **Step settings:** step note, note variation and the Scale setting.
- **Launchpad:** it has no Tonnetz controls.

## Development

If you want to do development on the firmware, the following is a quick guide on how to setup the development environment to get you going.

### Setup on macOS and Linux

First you have to clone this repository (make sure to add the `--recursive` option to also clone all the submodules):

```
git clone --recursive https://github.com/shatteredmass/performer.git
```

After cloning, enter the performer directory:

```
cd performer
```

Make sure you have a recent version of CMake installed. If you are on Linux, you might also want to install a few other packages. For Debian based systems, use:

```
sudo apt-get install libtool autoconf cmake libusb-1.0.0-dev libftdi-dev pkg-config
```

To compile for the hardware and allow flashing firmware you have to install the ARM toolchain and build OpenOCD:

```
make tools_install
```

Next, you have to setup the build directories:

```
make setup_stm32
```

If you also want to compile/run the simulator use:

```
make setup_sim
```

The simulator is great when developing new features. It allows for a faster development cycle and a better debugging experience.

### Setup on Windows

Currently, there is no native support for compiling the firmware on Windows. As a workaround, there is a Vagrantfile to allow setting up a Vagrant virtual machine running Linux for compiling the application.

First you have to clone this repository (make sure to add the `--recursive` option to also clone all the submodules):

```
git clone --recursive https://github.com/shatteredmass/performer.git
```

Next, go to https://www.vagrantup.com/downloads.html and download the latest Vagrant release. Once installed, use the following to setup the Vagrant machine:

```
cd performer
vagrant up
```

This will take a while. When finished, you have a virtual machine ready to go. To open a shell, use the following:

```
vagrant ssh
```

When logged in, you can follow the development instructions below, everything is now just the same as with a native development environment on macOS or Linux. The only difference is that while you have access to all the source code on your local machine, you use the virtual machine for compiling the source.

To stop the virtual machine, log out of the shell and use:

```
vagrant halt
```

You can also remove the virtual machine using:

```
vagrant destroy
```

### Build directories

After successfully setting up the development environment you should now have a list of build directories found under `build/[stm32|sim]/[release|debug]`. The `release` targets are used for compiling releases (more code optimization, smaller binaries) whereas the `debug` targets are used for compiling debug releases (less code optimization, larger binaries, better debugging support).

### Developing for the hardware

You will typically use the `release` target when building for the hardware. So you first have to enter the release build directory:

```
cd build/stm32/release
```

To compile everything, simply use:

```
make -j
```

Using the `-j` option is generally a good idea as it enables parallel building for faster build times.

To compile individual applications, use the following make targets:

- `make -j sequencer` - Main sequencer application
- `make -j sequencer_standalone` - Main sequencer application running without bootloader
- `make -j bootloader` - Bootloader
- `make -j tester` - Hardware tester application
- `make -j tester_standalone` - Hardware tester application running without bootloader

Building a target generates a list of files. For example, after building the sequencer application you should find the following files in the `src/apps/sequencer` directory relative to the build directory:

- `sequencer` - ELF binary (containing debug symbols)
- `sequencer.bin` - Raw binary
- `sequencer.hex` - Intel HEX file (for flashing)
- `sequencer.srec` - Motorola SREC file (for flashing)
- `sequencer.list` - List file containing full disassembly
- `sequencer.map` - Map file containing section/offset information of each symbol
- `sequencer.size` - Size file containing size of each section

If compiling the sequencer, an additional `UPDATE.DAT` file is generated which can be used for flashing the firmware using the bootloader.

To simplify flashing an application to the hardware during development, each application has an associated `flash` target. For example, to flash the bootloader followed by the sequencer application use:

```
make -j flash_bootloader
make -j flash_sequencer
```

Flashing to the hardware is done using OpenOCD. By default, this expects an Olimex ARM-USB-OCD-H JTAG to be attached to the USB port. You can easily reconfigure this to use a different JTAG by editing the `OPENOCD_INTERFACE` variable in the `src/platform/stm32/CMakeLists.txt` file. Make sure to change both occurrences. A list of available interfaces can be found in the `tools/openocd/share/openocd/scripts/interface` directory (or `/home/vagrant/tools/openocd/share/openocd/scripts/interface` when running the virtual machine).

### Developing for the simulator

Note that the simulator is only supported on macOS and Linux and does not currently run in the virtual machine required on Windows.

You will typically use the `debug` target when building for the simulator. So you first have to enter the debug build directory:

```
cd build/sim/debug
```

To compile everything, simply use:

```
make -j
```

To run the simulator, use the following:

```
./src/apps/sequencer/sequencer
```

Note that you have to start the simulator from the build directory in order for it to find all the assets.

### Running the tests

The unit and integration tests build with the simulator. To run them all from a simulator build directory, use:

```
make -j
ctest
```

The Envelope track and Tonnetz mode have their own suites:

- `TestTonnetz` - unit tests for the walk itself (moves, grids, range, octave folding)
- `envelope_chain`, `envelope_catchup`, `envelope_fuzz` - Envelope track timing, chaining and catch-up after gaps, run in a headless simulator
- `tonnetz_sim` - Tonnetz mode scenarios in a headless simulator: moves, advance sources, transport, mutes, linking, extra CV jacks
- `tonnetz_fuzz` - random settings and CV changes, checked against a reference model of the walk

The fuzz tests take `--seeds N --minutes M` (simulated minutes per seed). `ctest` runs them with short settings; longer runs, such as `./src/tests/integration/tonnetz_fuzz --seeds 40 --minutes 5`, are worth doing after engine changes.

### Source code directory structure

The following is a quick overview of the source code directory structure:

- `src` - Top level source directory
- `src/apps` - Applications
- `src/apps/bootloader` - Bootloader application
- `src/apps/hwconfig` - Hardware configuration files
- `src/apps/sequencer` - Main sequencer application
- `src/apps/tester` - Hardware tester application
- `src/core` - Core library used by both the sequencer and hardware tester application
- `src/libs` - Third party libraries
- `src/os` - Shared OS helpers
- `src/platform` - Platform abstractions
- `src/platform/sim` - Simulator platform
- `src/platform/stm32` - STM32 platform
- `src/test` - Test infrastructure
- `src/tests` - Unit and integration tests

The two platforms both have a common subdirectories:

- `drivers` - Device drivers
- `libs` - Third party libraries
- `os` - OS abstraction layer
- `test` - Test runners

The main sequencer application has the following structure:

- `asteroids` - Asteroids game
- `engine` - Engine responsible for running the sequencer core
- `model` - Data model storing the live state of the sequencer and many methods to change that state
- `python` - Python bindings for running tests using python
- `tests` - Python based tests
- `ui` - User interface

## Third Party Libraries

The following third party libraries are used in this project.

- [FreeRTOS](http://www.freertos.org)
- [libopencm3](https://github.com/libopencm3/libopencm3)
- [libusbhost](https://github.com/libusbhost/libusbhost)
- [NanoVG](https://github.com/memononen/nanovg)
- [FatFs](http://elm-chan.org/fsw/ff/00index_e.html)
- [stb_sprintf](https://github.com/nothings/stb/blob/master/stb_sprintf.h)
- [stb_image_write](https://github.com/nothings/stb/blob/master/stb_image_write.h)
- [soloud](https://sol.gfxile.net/soloud/)
- [RtMidi](https://www.music.mcgill.ca/~gary/rtmidi/)
- [pybind11](https://github.com/pybind/pybind11)
- [tinyformat](https://github.com/c42f/tinyformat)
- [args](https://github.com/Taywee/args)

## License

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)

This work is licensed under a [MIT License](https://opensource.org/licenses/MIT).
