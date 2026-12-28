#include "sim/Simulator.h"

#include <pybind11/pybind11.h>

namespace py = pybind11;

using namespace sim;

void register_simulator(py::module &m) {
    // ------------------------------------------------------------------------
    // Simulator
    // ------------------------------------------------------------------------

    py::class_<Simulator> simulator(m, "Simulator", py::dynamic_attr());
    simulator
        .def("wait", &Simulator::wait)
        .def("setButton", &Simulator::setButton)
        .def("setEncoder", &Simulator::setEncoder)
        .def("rotateEncoder", &Simulator::rotateEncoder)
        .def("setAdc", &Simulator::setAdc)
        .def("setDio", &Simulator::setDio)
        .def("sendMidi", &Simulator::sendMidi)
        .def("screenshot", &Simulator::screenshot)
        // the LCD as width * height bytes, one 4-bit gray level per pixel, row by row
        .def("lcd", [] (Simulator &simulator) {
            const auto &frameBuffer = simulator.targetState().lcd.state;
            return py::bytes(reinterpret_cast<const char *>(frameBuffer.data()), frameBuffer.size());
        })
        // an LED (MatrixMap index) as (red, green)
        .def("led", [] (Simulator &simulator, int index) {
            const auto &state = simulator.targetState().led.state;
            return py::make_tuple(bool(state[index * 2]), bool(state[index * 2 + 1]));
        })
        .def_property_readonly("targetState", &Simulator::targetState, py::return_value_policy::reference)
    ;

    // ------------------------------------------------------------------------
    // TargetTrace
    // ------------------------------------------------------------------------

    py::class_<TargetTrace> trace(m, "TargetTrace", py::dynamic_attr());
    trace
        .def(py::init<>())

        .def("saveToFile", &TargetTrace::saveToFile)
        .def("loadFromFile", &TargetTrace::loadFromFile)
        .def("saveToText", &TargetTrace::saveToText)
    ;
}
