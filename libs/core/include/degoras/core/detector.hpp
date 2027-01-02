/// @file detector.hpp
/// Interfaz de detección por modo (arquitectura.md §5.2): una estrategia por modo detrás de una interfaz común. Los
/// detectores reales son de las issues 19 y 20; aquí solo la interfaz. Los detectores controlables desde los tests
/// están en scripted_detector.hpp.
///
/// Hay dos interfaces: `TargetDetector` busca el objetivo del modo y `BeamDetector`, opcional y aparte, la punta
/// del haz cuando es secundario (modos estrellas y satélite). El haz secundario nunca cambia el estado del objetivo
/// (estados.md §7.5 y §10). En modo haz el objetivo es el haz y lo da el `TargetDetector` de ese modo.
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
    /// Haz visto por el propio detector del objetivo. En modo haz es lo que se publica en `laser_beam`. En los demás,
    /// solo si NO hay `BeamDetector`: si lo hay, manda él, también cuando no ve el haz o falla (arquitectura.md §5.2).
    std::optional<BeamDetection> beam;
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

    /// Olvida lo aprendido de fotogramas anteriores (ventana temporal, zona de búsqueda...), no la configuración. El
    /// pipeline lo llama al abrir una serie y al atender un reinicio, siempre antes de detectar y nunca a la vez que
    /// `detect`. Vacío por defecto: un detector sin memoria no lo necesita.
    virtual void reset() noexcept {}
};

/// Detector de la punta del haz, opcional y aparte del objetivo. El pipeline lo ejecuta en los modos estrellas y
/// satélite, no en modo haz, con cada fotograma utilizable, y su resultado solo va a `laser_beam` (contrato_salida.md
/// §2): no entra en la máquina de estados. `nullopt` = el haz no se ve. Como en `TargetDetector`, `detect` no es
/// `noexcept`: una excepción equivale a «no se ve», deja un aviso y no afecta al objetivo.
class BeamDetector
{
public:
    virtual ~BeamDetector() = default;
    virtual std::optional<BeamDetection> detect(const frame_source::Frame& frame, const ModeContext& context) = 0;

    /// Igual que `TargetDetector::reset`.
    virtual void reset() noexcept {}
};

}   // namespace degoras::core
