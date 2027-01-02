/// @file pipeline.hpp
/// Pipeline por fotograma (arquitectura.md §4, «un paso, en orden»): lee un fotograma de la fuente, ejecuta el detector
/// del objetivo y, si lo hay, el del haz, convierte con `calibration`, lee las señales externas, da el paso de la
/// `TrackingMachine`, marca `far_from_center` y devuelve el `FrameResult` del contrato de salida.
/// Sin hilos (un paso por llamada), sin Qt y sin excepciones hacia fuera (arquitectura.md §7).

#pragma once

// C++ INCLUDES
#include <chrono>       // std::chrono::milliseconds
#include <memory>       // std::unique_ptr
#include <optional>     // std::optional
#include <string>       // std::string
#include <vector>       // std::vector

// PROJECT INCLUDES
#include "degoras/calibration/bind.hpp"
#include "degoras/core/detector.hpp"
#include "degoras/core/tracking_machine.hpp"
#include "degoras/mount_signal/mount_signal.hpp"
#include "degoras/result/far_from_center.hpp"
#include "degoras/result/frame_result.hpp"
#include "frame_source/frame_source.hpp"

// NAMESPACES
namespace degoras::core
{

/// Configuración mínima del pipeline. Nada de leer ficheros todavía: quien construye la estructura carga el JSON de
/// calibración y crea la fuente y las señales.
struct PipelineConfig
{
    std::unique_ptr<frame_source::FrameSource> source;      // obligatoria
    calibration::CalibrationSet calibration;                // vacía = todas las cámaras en `Missing` (solo píxeles)
    calibration::BindOptions bind_options;
    std::unique_ptr<TargetDetector> detector;               // obligatorio
    std::unique_ptr<BeamDetector> beam_detector;            // nulo = no hay; si hay, sustituye a DetectionOutcome::beam
    std::unique_ptr<mount_signal::MountSignal> mount;       // nulo = señal no configurada (se trata como inactiva)
    std::unique_ptr<mount_signal::LaserFiring> laser;       // nulo = no configurada; solo informativa (estados.md §6.4)
    tracking::Mode mode = tracking::Mode::Stars;
    tracking::Params params = tracking::Params::defaults(tracking::Mode::Stars);
    /// Umbral de «lejos del centro» (contrato_salida.md §3; SUPUESTO del contrato: 120″).
    double far_from_center_threshold_arcsec = result::kDefaultFarFromCenterThresholdArcsec;
    /// Offset de apuntado del haz (contrato_salida.md §2, parámetro de la sesión; por defecto 0, 0).
    result::AimOffsetOutput aim_offset;
    /// SUPUESTO: elevación fija, de momento. La del cálculo con SuperNOVAS (`astrometry`) o la del encoder todavía no
    /// existen; sin ella no se publica dAz (calibracion.md §8.2).
    std::optional<calibration::Elevation> elevation;
    /// Plazo de `read()`; solo importa en directo y en `Realtime` (fuente_fotogramas.md §4).
    std::chrono::milliseconds read_timeout{1000};
};

class Pipeline
{
public:
    /// No abre nada: `open()` o el primer `step()` lo hacen.
    explicit Pipeline(PipelineConfig config) noexcept;
    ~Pipeline();
    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    /// Abre la fuente y enlaza la calibración con la serie (`bind(SeriesInfo)`, calibracion.md §11). Un `open()` posterior
    /// (serie nueva) reinicia la máquina con `ResetReason::NewSeries` (estados.md §9.1). Toda apertura correcta
    /// reinicia las señales y los detectores.
    frame_source::OpenResult open() noexcept;

    /// Un paso: una lectura, un resultado. No lanza. Con la sesión terminada, los pasos siguientes devuelven el último
    /// estado conservado (estados.md §3.2). SUPUESTO: si no se abrió, abre aquí; si `open()` falla, el resultado lleva
    /// `session_state = Failed` y el motivo en `warnings`.
    result::FrameResult step() noexcept;

    /// Pide parar a la fuente (seguro desde otro hilo); el siguiente `read()` da `EndOfSource` (estados.md §3.2).
    void request_stop() noexcept;

    /// Reinicio explícito en el siguiente paso (cambio de modo, orden del operador; estados.md §9.1): reinicia la
    /// máquina y, antes de detectar en ese paso, los detectores. Solo desde el hilo que llama a `step()`; desde otro
    /// hilo, `Session::request_reset`, que lo encola.
    void request_reset(tracking::ResetReason reason) noexcept;

    /// Cambio de referencia o de valores de calibración sin reinicio (estados.md §9.2): vuelve a enlazar y recalcula el
    /// desvío del vector retenido, que se pasa a la máquina con `rebind`; el último resultado conservado (base del de
    /// fallo) se pone al día con la vinculación nueva. No sirve para cambios de geometría (`reduction_k` distinto): eso es
    /// un reinicio, y el siguiente resultado lleva un aviso que lo dice.
    void set_bind_options(const calibration::BindOptions& options) noexcept;

    /// Fotograma del último paso (nulo si no hubo imagen: `Corrupt`, `Timeout`, fin de serie...). Lo usa `Session` para
    /// armar el `FrameOutput`; solo se llama desde el hilo que llama a `step()`.
    std::shared_ptr<const frame_source::Frame> last_frame() const noexcept { return last_frame_; }

    /// Tiempos del último paso, en milisegundos: lo que tardó `source.read()` (esperas incluidas) y el resto del paso
    /// (detección, conversión, señales, máquina y resultado). Medida de la issue 18 y de arquitectura.md §6.5.
    struct StepTiming
    {
        double read_ms = 0.0;
        double process_ms = 0.0;
    };
    StepTiming last_timing() const noexcept { return timing_; }

    const calibration::BoundCalibration& bound() const noexcept { return bound_; }
    const tracking::TrackingMachine& machine() const noexcept { return machine_; }

private:
    result::FrameResult step_impl();
    result::FrameResult failure_result(const std::string& message);
    void reset_detectors() noexcept;

    PipelineConfig cfg_;
    tracking::TrackingMachine machine_;
    calibration::BoundCalibration bound_;
    std::shared_ptr<const frame_source::SeriesInfo> series_;
    bool opened_ = false;
    bool ever_opened_ = false;
    bool open_failed_ = false;                 // el último `open()` falló: `step()` no vuelve a abrir, publica `Fatal`
    bool failed_ = false;                      // una excepción interna dejó el pipeline en Failed (arquitectura.md §7)
    std::vector<std::string> open_warnings_;   // avisos de open(), se publican con el primer resultado
    std::vector<std::string> notices_;         // avisos de órdenes (p. ej. `set_bind_options`), con el siguiente resultado
    std::optional<tracking::ResetReason> pending_reset_;
    bool detectors_reset_pending_ = false;     // `request_reset` sin atender; `open()` ya los reinicia y lo borra
    std::optional<result::FrameResult> last_;  // último resultado: base del resultado de fallo
    std::uint64_t last_index_ = 0;
    std::shared_ptr<const frame_source::Frame> last_frame_;
    StepTiming timing_;
    mount_signal::MountReading last_mount_{};
    tracking::LaserFiringStatus last_laser_ = tracking::LaserFiringStatus::NotConfigured;
};

}   // namespace degoras::core
