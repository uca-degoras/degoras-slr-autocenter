/// @file detector.hpp
/// Interfaz de detección por modo (arquitectura.md §5.2): una estrategia por modo detrás de una interfaz común. Los
/// detectores reales son de las issues 19 y 20; aquí solo la interfaz y un detector controlable desde los tests.
///
/// El detector produce «candidata o ninguna» (estados.md §2, [Decidido]) con los indicadores de emborronamiento y cambio
/// global que consume `StepInput`, y lo que `FrameResult` pide de la detección (contrato_salida.md §2): métricas del
/// objetivo, estrellas de campo y la punta del haz. No convierte a arcsec: eso lo hace el pipeline con `calibration`.

#pragma once

// C++ INCLUDES
#include <optional>     // std::optional
#include <vector>       // std::vector

// PROJECT INCLUDES
#include "degoras/result/frame_result.hpp"   // result::StarDetection, tracking::Mode
#include "frame_source/frame_source.hpp"     // frame_source::Frame

// NAMESPACES
namespace degoras::core
{

/// Lo que cada modo necesita saber. SUPUESTO: arquitectura.md §5.2 habla de `ModeContext` con «la WCS en estrellas,
/// nada más en satélite»; no hay WCS todavía (la issue de astrometría no está integrada), así que de momento solo lleva
/// el modo.
struct ModeContext
{
    tracking::Mode mode = tracking::Mode::Stars;
};

/// Punta del cono del haz, en píxeles del fotograma (contrato_salida.md §2: marca la posición del láser).
struct BeamDetection
{
    double tip_x_px = 0.0;
    double tip_y_px = 0.0;
};

/// Resultado de detectar en un fotograma.
struct DetectionOutcome
{
    bool found = false;                      // «candidata o ninguna»
    double x_px = 0.0;                       // centroide en píxeles del fotograma (reducido si reduction_k > 1)
    double y_px = 0.0;
    bool blur = false;                       // emborronamiento (estados.md §5)
    bool global_change = false;              // cambio global de la imagen (estados.md §5)
    std::optional<double> fwhm_px;           // TargetMetrics (contrato_salida.md §2)
    std::optional<double> peak_adu;
    bool saturated = false;
    std::optional<BeamDetection> beam;       // haz visto en este fotograma (secundario o principal)
    std::vector<result::StarDetection> stars;
};

/// Estrategia de detección. SUPUESTO: arquitectura.md §5.2 la declara `noexcept`, pero un detector real usa OpenCV y
/// `dpot`, que pueden lanzar. Un `noexcept` virtual cuyo cuerpo lanza llama a `std::terminate`, y el requisito es que no
/// haya cierres (contexto §5). Por eso `detect` NO es `noexcept` y el pipeline lo envuelve en try/catch: una excepción
/// equivale a «sin candidata» y deja un aviso. Los detectores propios deben seguir sin lanzar.
class TargetDetector
{
public:
    virtual ~TargetDetector() = default;
    virtual DetectionOutcome detect(const frame_source::Frame& frame, const ModeContext& context) = 0;
};

}   // namespace degoras::core
