/// @file rasa.cpp
/// Método de la RASA (port de `satelite_orientado.py`).

// C++ INCLUDES
#include <utility>      // std::move

// PROJECT INCLUDES
#include "satellite/rasa.hpp"

// NAMESPACES
namespace degoras::core::satellite
{

struct RasaDetector::Impl
{
    RasaSatelliteConfig cfg;
};

RasaDetector::RasaDetector(RasaSatelliteConfig config) : impl_(std::make_unique<Impl>(Impl{std::move(config)})) {}
RasaDetector::~RasaDetector() = default;

DetectionOutcome RasaDetector::detect(const frame_source::Frame&, SatelliteDiagnostics& diagnostics)
{
    diagnostics = {};
    return {};
}

void RasaDetector::reset() noexcept {}

}   // namespace degoras::core::satellite
