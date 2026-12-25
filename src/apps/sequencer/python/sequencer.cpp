#include "SequencerApp.h"
#include "model/Model.h"

#include <pybind11/pybind11.h>

namespace py = pybind11;
using namespace py::literals;

void register_project(py::module &m);

void register_sequencer(py::module &m) {
    // ------------------------------------------------------------------------
    // Sequencer
    // ------------------------------------------------------------------------

    py::class_<SequencerApp> sequencer(m, "Sequencer");
    sequencer
        .def_property_readonly("model", [] (SequencerApp &app) { return &app.model; })
        .def_property_readonly("engine", [] (SequencerApp &app) { return &app.engine; })
    ;

    // ------------------------------------------------------------------------
    // Engine
    // ------------------------------------------------------------------------

    py::class_<Engine> engine(m, "Engine");
    engine
        .def("clockStart", &Engine::clockStart)
        .def("clockReset", &Engine::clockReset)
        .def_property_readonly("clockRunning", &Engine::clockRunning)
        .def_property_readonly("recording", &Engine::recording)
        .def("queueEnvelopeTrigger", &Engine::queueEnvelopeTrigger, "trackIndex"_a)
        .def("envelopeTrackEngine", [] (Engine &engine, int trackIndex) {
            return &engine.trackEngine(trackIndex).as<EnvelopeTrackEngine>();
        }, py::return_value_policy::reference)
    ;

    py::class_<EnvelopeTrackEngine> envelopeTrackEngine(m, "EnvelopeTrackEngine");
    envelopeTrackEngine
        .def("trigger", static_cast<void (EnvelopeTrackEngine::*)()>(&EnvelopeTrackEngine::trigger))
        .def_property_readonly("runActive", &EnvelopeTrackEngine::runActive)
        .def_property_readonly("runEnvelopeIndex", &EnvelopeTrackEngine::runEnvelopeIndex)
        .def_property_readonly("runsStarted", &EnvelopeTrackEngine::runsStarted)
        .def_property_readonly("endsFired", &EnvelopeTrackEngine::endsFired)
        .def_property_readonly("cv", [] (EnvelopeTrackEngine &engine) { return engine.cvOutput(0); })
        .def_property_readonly("gate", [] (EnvelopeTrackEngine &engine) { return engine.gateOutput(0); })
    ;

    // ------------------------------------------------------------------------
    // Model
    // ------------------------------------------------------------------------

    py::class_<Model> model(m, "Model");
    model
        .def_property_readonly("project", [] (Model &model) { return &model.project(); })
    ;

    register_project(m);
}
