#pragma once

// C++ INCLUDES
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

// QT INCLUDES
#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>

// PROJECT INCLUDES
#include "SessionOverlayGeometry.h"
#include "degoras/calibration/bind.hpp"
#include "degoras/calibration/calibration.hpp"
#include "degoras/core/detector.hpp"
#include "degoras/core/pipeline.hpp"
#include "degoras/core/result_sink.hpp"
#include "degoras/core/session.hpp"
#include "degoras/mount_signal/mount_signal.hpp"
#include "degoras/result/frame_result.hpp"
#include "frame_source/frame_source.hpp"

namespace degoras::gui
{

/// Configuración de alto nivel para arrancar una sesión PNG desde la interfaz gráfica.
struct GuiSessionConfig
{
    std::filesystem::path png_directory;
    std::filesystem::path calibration_json_path = "config/calibration.json";
    frame_source::PaceMode pace_mode = frame_source::PaceMode::Realtime;
    double speed_factor = 1.0;
    std::optional<frame_source::Nanos> frame_period;
    tracking::Mode mode = tracking::Mode::Satellite;
    calibration::BindOptions bind_options;
    result::AimOffsetOutput aim_offset;
    std::optional<calibration::Elevation> elevation;
    bool enable_manual_mount = true;
    bool auto_stretch_image = false;
    std::chrono::milliseconds read_timeout{1000};
};

/// Puente entre `degoras::core::Session` (hilo de procesado, sin Qt) y la interfaz Qt Widgets.
///
/// Responsabilidades (Parte A de la issue 22):
/// - Arrancar, detener y reiniciar `core::Session` sin bloquear el hilo de Qt.
/// - Recibir `core::FrameOutput` mediante `core::LatestSink` («último gana») con coalescencia
///   de avisos hacia el hilo de Qt para no saturar la cola de eventos.
/// - Convertir `frame_source::Frame` a `QImage`.
/// - Calcular y emitir `SessionOverlayGeometry` a partir de `libs/calibration`.
/// - Aplicar controles del operador (`requestReset`, `setBindOptions`, `setReference`,
///   `setManualReference`) y accionar `ManualControl::set_active()` directamente para la señal
///   «Montura en tránsito» (interfaz_qt.md §1.3).
class GuiSessionController : public QObject
{
    Q_OBJECT

public:
    using DetectorFactory = std::function<std::unique_ptr<core::TargetDetector>(tracking::Mode)>;

    explicit GuiSessionController(QObject* parent = nullptr);
    ~GuiSessionController() override;

    GuiSessionController(const GuiSessionController&) = delete;
    GuiSessionController& operator=(const GuiSessionController&) = delete;

    /// Permite inyectar una fábrica de detectores (p. ej. issues 19/20 o un detector de prueba).
    /// Si no se configura, se usa un detector nulo seguro (sin detección) que no lanza excepciones.
    void setDetectorFactory(DetectorFactory factory);

    /// Activa o desactiva el reescalado automático min-max al convertir fotogramas a QImage.
    void setAutoStretchImage(bool enabled);
    bool autoStretchImage() const noexcept { return m_autoStretchImage; }

    /// Limita el ancho de la vista previa `QImage` (0 = resolución completa) para no bloquear Qt
    /// con sensores de gran formato (p. ej. 6248×4176). Las coordenadas del overlay siguen en
    /// resolución real del fotograma (`latestSourceFrameSize()`).
    void setMaxDisplayWidth(int maxWidth);
    int maxDisplayWidth() const noexcept { return m_maxDisplayWidth; }
    QSize latestSourceFrameSize() const noexcept { return m_latestSourceSize; }

    /// Arranca una sesión leyendo una carpeta de PNG con `PngSequenceSource` + `PacedSource`.
    /// Si ya había una sesión en marcha, la detiene limpiamente antes de iniciar la nueva.
    bool startPngSession(const GuiSessionConfig& config);

    /// Arranca una sesión con un `PipelineConfig` ya construido (útil para tests, simulador o
    /// fuentes en memoria). Opcionalmente recibe el `ManualControl` asociado al `ManualMount`.
    bool startCustomSession(
        core::PipelineConfig config,
        std::shared_ptr<mount_signal::ManualControl> mountControl = nullptr);

    /// Detiene la sesión en curso de forma limpia (`request_stop()` + `join()`). Idempotente.
    void stop();

    /// Pide reinicio de la máquina de estados en el siguiente paso (seguro entre hilos).
    void requestReset(tracking::ResetReason reason = tracking::ResetReason::Operator);

    /// Actualiza las opciones de enlace de calibración en caliente sin reiniciar la sesión.
    void setBindOptions(const calibration::BindOptions& options);

    /// Atajo: cambia el punto de referencia activo (`sensor_center`, `field_stop`, `receiver_axis`,
    /// `frame_center`, `manual`).
    void setReference(const QString& referenceName);

    /// Atajo: fija el punto de referencia manual (en píxeles del fotograma) y selecciona `manual`.
    void setManualReference(double xPx, double yPx);

    /// Control directo de la señal simulada «Montura en tránsito» (interfaz_qt.md §1.3):
    /// llama a `ManualControl::set_active(active)` sin pasar por la cola de órdenes de `core`.
    void setMountTransitActive(bool active);

    bool isRunning() const noexcept;
    core::SessionStats stats() const;
    std::shared_ptr<const core::FrameOutput> latestOutput() const;
    const QImage& latestImage() const noexcept { return m_latestImage; }
    const SessionOverlayGeometry& overlayGeometry() const noexcept { return m_overlayGeometry; }

signals:
    /// Emitida en el hilo de Qt cada vez que hay un nuevo fotograma/resultado disponible.
    /// Si el fotograma actual no trae imagen (`Corrupt`, `Timeout`, fin de serie), conserva la
    /// última imagen válida (o `QImage` nulo si todavía no llegó ninguna).
    void frameOutputReady(const QImage& image, const degoras::result::FrameResult& result);

    /// Emitida cuando cambia la geometría estática de sesión para el overlay (escala, giro,
    /// `field_stop`, C-SPAD).
    void overlayGeometryChanged(const degoras::gui::SessionOverlayGeometry& geometry);

    /// Emitida una sola vez al terminar la sesión (`Finished` o `Failed`).
    void sessionFinished(degoras::tracking::SessionState finalState, const QString& failureMessage);

    /// Emitida cuando hay avisos o errores de configuración (p. ej. carga del JSON de calibración).
    void configurationWarning(const QString& message);

private slots:
    void drainLatestOutput();

private:
    void stopInternal(bool emitFinalOutput);
    void updateOverlayGeometryIfNeeded(const std::shared_ptr<const frame_source::SeriesInfo>& series);

    DetectorFactory m_detectorFactory;
    bool m_autoStretchImage = false;
    int m_maxDisplayWidth = 1600;
    QSize m_latestSourceSize;

    calibration::CalibrationSet m_calibrationSet;
    calibration::BindOptions m_bindOptions;
    std::shared_ptr<const frame_source::SeriesInfo> m_lastSeries;
    SessionOverlayGeometry m_overlayGeometry;

    std::shared_ptr<mount_signal::ManualControl> m_mountControl;
    std::shared_ptr<core::LatestSink> m_sink;
    std::unique_ptr<core::Session> m_session;

    mutable std::mutex m_lastFrameMutex;
    std::shared_ptr<const frame_source::Frame> m_lastValidFrame;
    std::shared_ptr<const frame_source::Frame> m_renderedFrame;

    std::atomic<bool> m_deliveryPending{false};
    bool m_finishedEmitted = false;
    std::shared_ptr<const core::FrameOutput> m_latestOutput;
    QImage m_latestImage;
};

} // namespace degoras::gui
