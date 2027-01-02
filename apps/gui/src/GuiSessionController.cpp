#include "GuiSessionController.h"

// C++ INCLUDES
#include <utility>

// QT INCLUDES
#include <QMetaObject>

// PROJECT INCLUDES
#include "FrameImageConverter.h"

namespace degoras::gui
{
namespace
{

/// Detector de respaldo seguro mientras se integran los detectores reales de las issues 19 y 20.
class NullDetector final : public core::TargetDetector
{
public:
    core::DetectionOutcome detect(const frame_source::Frame&, const core::ModeContext&) override
    {
        return {};
    }
};

} // namespace

GuiSessionController::GuiSessionController(QObject* parent)
    : QObject(parent)
{
}

GuiSessionController::~GuiSessionController()
{
    stopInternal(false);
}

void GuiSessionController::setDetectorFactory(DetectorFactory factory)
{
    m_detectorFactory = std::move(factory);
}

void GuiSessionController::setAutoStretchImage(bool enabled)
{
    if (m_autoStretchImage == enabled) {
        return;
    }
    m_autoStretchImage = enabled;
    m_renderedFrame.reset();

    // Si ya hay un fotograma en pantalla (p. ej. sesión en pausa o terminada), re-renderiza al vuelo.
    if (m_latestOutput) {
        std::shared_ptr<const frame_source::Frame> frameToRender = m_latestOutput->frame;
        if (!frameToRender) {
            std::lock_guard<std::mutex> lock(m_lastFrameMutex);
            frameToRender = m_lastValidFrame;
        }
        if (frameToRender) {
            m_latestSourceSize = QSize(frameToRender->image.width, frameToRender->image.height);
            m_latestImage = frameToQImage(frameToRender.get(), m_autoStretchImage, m_maxDisplayWidth);
            m_renderedFrame = frameToRender;
            emit frameOutputReady(m_latestImage, m_latestOutput->result);
        }
    }
}

void GuiSessionController::setMaxDisplayWidth(int maxWidth)
{
    m_maxDisplayWidth = maxWidth > 0 ? maxWidth : 0;
    m_renderedFrame.reset();
}

bool GuiSessionController::startPngSession(const GuiSessionConfig& config)
{
    stopInternal(false);

    m_autoStretchImage = config.auto_stretch_image;

    // 1. Carga opcional de calibración (si falla o falta, seguimos en modo solo píxeles).
    calibration::CalibrationSet calSet;
    if (!config.calibration_json_path.empty()) {
        auto loadRes = calibration::CalibrationSet::load_file(config.calibration_json_path);
        for (const auto& w : loadRes.warnings) {
            emit configurationWarning(
                QString::fromStdString("Calibración [" + w.where + "]: " + w.message));
        }
        for (const auto& e : loadRes.errors) {
            emit configurationWarning(
                QString::fromStdString("Error calibración [" + e.where + "]: " + e.message));
        }
        if (loadRes.set.has_value()) {
            calSet = std::move(*loadRes.set);
        }
    }

    // 2. Fuente PNG envuelta en PacedSource (Fast o Realtime).
    frame_source::PngSequenceConfig pngCfg;
    pngCfg.directory = config.png_directory.string();
    pngCfg.frame_period = config.frame_period;

    auto pngSource = std::make_unique<frame_source::PngSequenceSource>(std::move(pngCfg));
    auto pacedSource = std::make_unique<frame_source::PacedSource>(
        std::move(pngSource), config.pace_mode, config.speed_factor);

    // 3. Señal manual de montura (si está habilitada).
    std::unique_ptr<mount_signal::MountSignal> mountSignal;
    std::shared_ptr<mount_signal::ManualControl> mountControl;
    if (config.enable_manual_mount) {
        auto manualMount = mount_signal::make_manual_mount();
        mountSignal = std::move(manualMount.signal);
        mountControl = std::move(manualMount.control);
    }

    // 4. Detector (inyectado o respaldo seguro).
    std::unique_ptr<core::TargetDetector> detector;
    if (m_detectorFactory) {
        detector = m_detectorFactory(config.mode);
    }
    if (!detector) {
        detector = std::make_unique<NullDetector>();
    }

    // 5. Construcción de PipelineConfig.
    core::PipelineConfig pipeCfg;
    pipeCfg.source = std::move(pacedSource);
    pipeCfg.calibration = std::move(calSet);
    pipeCfg.bind_options = config.bind_options;
    pipeCfg.detector = std::move(detector);
    pipeCfg.mount = std::move(mountSignal);
    pipeCfg.mode = config.mode;
    pipeCfg.params = tracking::Params::defaults(config.mode);
    pipeCfg.aim_offset = config.aim_offset;
    pipeCfg.elevation = config.elevation;
    pipeCfg.read_timeout = config.read_timeout;

    return startCustomSession(std::move(pipeCfg), std::move(mountControl));
}

bool GuiSessionController::startCustomSession(
    core::PipelineConfig config,
    std::shared_ptr<mount_signal::ManualControl> mountControl)
{
    stopInternal(false);

    m_calibrationSet = config.calibration;
    m_bindOptions = config.bind_options;
    m_lastSeries.reset();
    m_overlayGeometry = {};
    m_latestOutput.reset();
    m_latestImage = {};
    m_latestSourceSize = {};
    m_renderedFrame.reset();
    {
        std::lock_guard<std::mutex> lock(m_lastFrameMutex);
        m_lastValidFrame.reset();
    }
    m_finishedEmitted = false;
    m_deliveryPending.store(false, std::memory_order_relaxed);
    m_mountControl = std::move(mountControl);

    // LatestSink con coalescencia: nunca bloquea el hilo de procesado ni satura la cola de Qt.
    m_sink = std::make_shared<core::LatestSink>([this]() {
        bool expected = false;
        if (m_deliveryPending.compare_exchange_strong(
                expected, true, std::memory_order_acq_rel)) {
            QMetaObject::invokeMethod(
                this,
                &GuiSessionController::drainLatestOutput,
                Qt::QueuedConnection);
        }
    });

    // Conserva el último `Frame` no nulo sin copiar píxeles (solo shared_ptr) para que, incluso en
    // modo Fast sobre series cortas donde `EndOfSource` (`frame == nullptr`) sobreescribe el slot
    // antes de que Qt repinte, la interfaz conserve el último fotograma válido (interfaz_qt.md §4.2).
    auto wrapperSink = std::make_shared<core::CallbackSink>(
        [this, latest = m_sink](std::shared_ptr<const core::FrameOutput> output) {
            if (output && output->frame) {
                std::lock_guard<std::mutex> lock(m_lastFrameMutex);
                m_lastValidFrame = output->frame;
            }
            latest->push(std::move(output));
        });

    m_session = std::make_unique<core::Session>(std::move(config), std::move(wrapperSink));
    const bool ok = m_session->start();
    if (!ok) {
        const QString failure = QString::fromStdString(m_session->failure());
        m_finishedEmitted = true;
        emit sessionFinished(tracking::SessionState::Failed, failure);
    }
    return ok;
}

void GuiSessionController::stop()
{
    stopInternal(true);
}

void GuiSessionController::stopInternal(bool emitFinalOutput)
{
    if (m_session) {
        m_session->request_stop();
        m_session->join();
        if (emitFinalOutput) {
            drainLatestOutput();
        }
        m_session.reset();
    }
    m_sink.reset();
    m_mountControl.reset();
    {
        std::lock_guard<std::mutex> lock(m_lastFrameMutex);
        m_lastValidFrame.reset();
    }
    m_renderedFrame.reset();
    m_deliveryPending.store(false, std::memory_order_relaxed);
}

void GuiSessionController::requestReset(tracking::ResetReason reason)
{
    if (m_session) {
        m_session->request_reset(reason);
    }
}

void GuiSessionController::setBindOptions(const calibration::BindOptions& options)
{
    m_bindOptions = options;
    if (m_session) {
        m_session->set_bind_options(options);
    }
    if (m_lastSeries) {
        m_overlayGeometry =
            computeSessionOverlayGeometry(m_calibrationSet, *m_lastSeries, m_bindOptions);
        emit overlayGeometryChanged(m_overlayGeometry);
    }
}

void GuiSessionController::setReference(const QString& referenceName)
{
    calibration::BindOptions opts = m_bindOptions;
    opts.reference = referenceName.toStdString();
    if (opts.reference != "manual") {
        opts.manual_reference.reset();
    }
    setBindOptions(opts);
}

void GuiSessionController::setManualReference(double xPx, double yPx)
{
    calibration::BindOptions opts = m_bindOptions;
    opts.reference = "manual";
    opts.manual_reference = std::make_pair(xPx, yPx);
    setBindOptions(opts);
}

void GuiSessionController::setMountTransitActive(bool active)
{
    if (m_mountControl) {
        m_mountControl->set_active(active);
    }
}

bool GuiSessionController::isRunning() const noexcept
{
    return m_session && m_session->started() && !m_session->finished();
}

core::SessionStats GuiSessionController::stats() const
{
    return m_session ? m_session->stats() : core::SessionStats{};
}

std::shared_ptr<const core::FrameOutput> GuiSessionController::latestOutput() const
{
    return m_latestOutput;
}

void GuiSessionController::drainLatestOutput()
{
    m_deliveryPending.store(false, std::memory_order_release);

    if (!m_sink) {
        return;
    }

    auto out = m_sink->take();
    if (!out) {
        return;
    }

    m_latestOutput = out;

    std::shared_ptr<const frame_source::Frame> frameToRender = out->frame;
    if (!frameToRender) {
        std::lock_guard<std::mutex> lock(m_lastFrameMutex);
        frameToRender = m_lastValidFrame;
    }

    if (frameToRender && frameToRender->series) {
        updateOverlayGeometryIfNeeded(frameToRender->series);
    }

    if (frameToRender && frameToRender != m_renderedFrame) {
        m_latestSourceSize = QSize(frameToRender->image.width, frameToRender->image.height);
        m_latestImage = frameToQImage(frameToRender.get(), m_autoStretchImage, m_maxDisplayWidth);
        m_renderedFrame = frameToRender;
    }

    emit frameOutputReady(m_latestImage, out->result);

    const auto sessionState = out->result.session_state;
    if (!m_finishedEmitted &&
        (sessionState == tracking::SessionState::Finished ||
         sessionState == tracking::SessionState::Failed)) {
        m_finishedEmitted = true;
        const QString failure =
            m_session ? QString::fromStdString(m_session->failure()) : QString{};
        emit sessionFinished(sessionState, failure);
    }
}

void GuiSessionController::updateOverlayGeometryIfNeeded(
    const std::shared_ptr<const frame_source::SeriesInfo>& series)
{
    if (!series || series == m_lastSeries) {
        return;
    }
    m_lastSeries = series;
    m_overlayGeometry =
        computeSessionOverlayGeometry(m_calibrationSet, *m_lastSeries, m_bindOptions);
    emit overlayGeometryChanged(m_overlayGeometry);
}

} // namespace degoras::gui
