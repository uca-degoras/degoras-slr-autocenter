/// @file rasa.hpp
/// Método de la RASA (port de `satelite_orientado.py`). Cabecera interna de `core`.

#pragma once

// C++ INCLUDES
#include <memory>       // std::unique_ptr

// PROJECT INCLUDES
#include "degoras/core/satellite_detector.hpp"

// NAMESPACES
namespace degoras::core::satellite
{

class RasaDetector
{
public:
    explicit RasaDetector(RasaSatelliteConfig config);
    ~RasaDetector();
    RasaDetector(const RasaDetector&) = delete;
    RasaDetector& operator=(const RasaDetector&) = delete;

    /// `frame` ya viene comprobado por `SatelliteDetector`: con píxeles, del tipo adecuado y del mismo tamaño, formato y
    /// serie que el anterior desde el último `reset`. Rellena `diagnostics` entero.
    DetectionOutcome detect(const frame_source::Frame& frame, SatelliteDiagnostics& diagnostics);

    /// Olvida la ventana, la puerta y el movimiento del campo.
    void reset() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}   // namespace degoras::core::satellite
