/// @file mc585.hpp
/// Método de la 585MC (port de `satelite_585.py`, `colores`). Cabecera interna de `core`.

#pragma once

// C++ INCLUDES
#include <memory>       // std::unique_ptr

// PROJECT INCLUDES
#include "degoras/core/satellite_detector.hpp"

// NAMESPACES
namespace degoras::core::satellite
{

class Mc585Detector
{
public:
    explicit Mc585Detector(Mc585SatelliteConfig config);
    ~Mc585Detector();
    Mc585Detector(const Mc585Detector&) = delete;
    Mc585Detector& operator=(const Mc585Detector&) = delete;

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
