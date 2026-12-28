#pragma once

// Shared rig for the Envelope Track simulator tests: a headless simulated device
// (drivers + model + engine, no UI, no window) and small helpers.

#include "model/Model.h"
#include "model/ProjectVersion.h"
#include "engine/Engine.h"

#include "drivers/Adc.h"
#include "drivers/ClockTimer.h"
#include "drivers/Dac.h"
#include "drivers/Dio.h"
#include "drivers/GateOutput.h"
#include "drivers/Midi.h"
#include "drivers/UsbMidi.h"

#include "sim/Simulator.h"

#include "core/io/VersionedSerializedReader.h"
#include "core/io/VersionedSerializedWriter.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

//----------------------------------------
// Check reporting
//----------------------------------------

static int g_failures = 0;
static const char *g_case = "";

#define CHECK(_cond_, _fmt_, ...)                                                   \
    do {                                                                            \
        if (!(_cond_)) {                                                            \
            ++g_failures;                                                           \
            std::printf("FAIL [%s] %s:%d: " _fmt_ "\n", g_case, __FILE__, __LINE__, ##__VA_ARGS__); \
        }                                                                           \
    } while (0)

//----------------------------------------
// Simulated device
//----------------------------------------

typedef EnvelopeTrack::Event Event;
typedef std::function<void(Project &)> Configure;

struct Device {
    ClockTimer clockTimer;
    Adc adc;
    Dac dac;
    Dio dio;
    GateOutput gateOutput;
    Midi midi;
    UsbMidi usbMidi;
    Model model;
    Engine engine;

    // boots like SequencerApp: clear project, configure it (stands in for loading one), init engine
    Device(const Configure &configure) :
        engine(model, clockTimer, adc, dac, dio, gateOutput, midi, usbMidi)
    {
        // Routing keeps its routed flags in process-global state; start each device clean
        for (int target = 0; target < int(Routing::Target::Last); ++target) {
            Routing::setRouted(Routing::Target(target), 0xff, false);
        }
        model.init();
        if (configure) {
            configure(model.project());
        }
        engine.init();
    }
};

class Rig {
public:
    Rig(Configure configure, uint32_t startTick = 0) :
        _sim({
            .create = [this, configure] () { _device.reset(new Device(configure)); },
            .destroy = [this] () { _device.reset(); },
            .update = [this] () {
                _device->engine.update();
                if (_onPass) {
                    _onPass();
                }
            }
        })
    {
        _sim.setTicks(startTick);
        // the first step creates the device and runs one engine pass
        _sim.wait(1);
    }

    // run n engine passes (n simulated ms)
    void run(int ms) { _sim.wait(ms); }

    // let ms of time pass with no engine pass, as when a pass runs late (engine locked, suspended)
    void skip(int ms) { _sim.setTicks(now() + ms); }

    // the time the next engine pass will see
    uint32_t now() { return uint32_t(_sim.ticks()); }

    void setCv(int channel, float volts) { _sim.setAdc(channel, volts); }

    void onPass(std::function<void()> onPass) { _onPass = onPass; }

    Engine &engine() { return _device->engine; }
    Model &model() { return _device->model; }
    // the DAC code the firmware last wrote to a channel, as the simulator recorded it
    uint16_t dac(int channel) { return _sim.targetState().dac.state[channel]; }
    // the gate jacks as the simulator recorded them
    bool gateJack(int channel) { return _sim.targetState().gateOutput.state[channel]; }
    Project &project() { return _device->model.project(); }
    EnvelopeTrack &track(int index) { return project().track(index).envelopeTrack(); }
    EnvelopeTrack::Envelope &envelope(int trackIndex, int envelopeIndex, int pattern = 0) {
        return track(trackIndex).sequence(pattern).envelope(envelopeIndex);
    }
    EnvelopeTrackEngine &env(int index) { return engine().trackEngine(index).as<EnvelopeTrackEngine>(); }

    float cv(int index) { return env(index).cvOutput(0); }
    bool gate(int index) { return env(index).gateOutput(0); }

private:
    // order matters: the simulator is destroyed first, and its destructor resets _device,
    // so _device (and _onPass) must still be alive at that point
    std::unique_ptr<Device> _device;
    std::function<void()> _onPass;
    sim::Simulator _sim;
};

// log length index helpers (see EnvelopeTrack::lengthIndexToMs)
static constexpr int Ms1 = 0;
static constexpr int S1 = EnvelopeTrack::LengthIndexOneSecond;
static constexpr int H1 = EnvelopeTrack::LengthIndexMax;
static constexpr int Zero = EnvelopeTrack::ZeroLengthIndex;

static int indexForMs(float ms) {
    // nearest index; good enough for setting up tests, which always read the real length back
    int best = 0;
    for (int i = 0; i <= EnvelopeTrack::LengthIndexMax; ++i) {
        if (std::fabs(EnvelopeTrack::lengthIndexToMs(i) - ms) < std::fabs(EnvelopeTrack::lengthIndexToMs(best) - ms)) {
            best = i;
        }
    }
    return best;
}

static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

static void setFixed(EnvelopeTrack::Envelope &e, int rise, int top, int fall) {
    e.rise().setSource(0);
    e.rise().setFixedIndex(rise);
    e.top().setSource(0);
    e.top().setFixedIndex(top, true);
    e.fall().setSource(0);
    e.fall().setFixedIndex(fall);
}

static void makeEnvelopeTracks(Project &project, int count) {
    for (int i = 0; i < count; ++i) {
        project.setTrackMode(i, Track::TrackMode::Envelope);
    }
}

//----------------------------------------
// Project save/load in memory
//----------------------------------------

static std::vector<uint8_t> writeProject(const Project &project, uint32_t version = ProjectVersion::Latest) {
    std::vector<uint8_t> data;
    VersionedSerializedWriter writer(
        [&data] (const void *p, size_t len) { auto b = static_cast<const uint8_t *>(p); data.insert(data.end(), b, b + len); },
        version
    );
    project.write(writer);
    return data;
}

static bool readProject(Project &project, const std::vector<uint8_t> &data) {
    size_t pos = 0;
    VersionedSerializedReader reader(
        [&] (void *p, size_t len) {
            if (pos + len <= data.size()) { std::memcpy(p, data.data() + pos, len); }
            pos += len;
        },
        ProjectVersion::Latest
    );
    return project.read(reader);
}
