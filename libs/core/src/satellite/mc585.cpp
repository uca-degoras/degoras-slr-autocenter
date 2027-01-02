/// @file mc585.cpp
/// Método de la 585MC (port de `satelite_585.py`, `colores`).

// C++ INCLUDES
#include <utility>      // std::move

// PROJECT INCLUDES
#include "satellite/mc585.hpp"

// NAMESPACES
namespace degoras::core::satellite
{

struct Mc585Detector::Impl
{
    Mc585SatelliteConfig cfg;
};

Mc585Detector::Mc585Detector(Mc585SatelliteConfig config) : impl_(std::make_unique<Impl>(Impl{std::move(config)})) {}
Mc585Detector::~Mc585Detector() = default;

DetectionOutcome Mc585Detector::detect(const frame_source::Frame&, SatelliteDiagnostics& diagnostics)
{
    diagnostics = {};
    return {};
}

void Mc585Detector::reset() noexcept {}

}   // namespace degoras::core::satellite
