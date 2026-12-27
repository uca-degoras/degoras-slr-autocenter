#include "MainWindow.h"
#include "OverlayCanvasWidget.h"

// C++ INCLUDES
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// QT INCLUDES
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyleOptionSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace
{
constexpr double kPi = 3.14159265358979323846;

QString modeName(degoras::tracking::Mode mode)
{
    switch (mode) {
    case degoras::tracking::Mode::Stars: return QStringLiteral("Estrellas");
    case degoras::tracking::Mode::Satellite: return QStringLiteral("Satélite");
    case degoras::tracking::Mode::Beam: return QStringLiteral("Haz láser");
    }
    return QStringLiteral("Desconocido");
}

QString sessionStateName(degoras::tracking::SessionState state)
{
    switch (state) {
    case degoras::tracking::SessionState::Running: return QStringLiteral("Running");
    case degoras::tracking::SessionState::Finished: return QStringLiteral("Finished");
    case degoras::tracking::SessionState::Failed: return QStringLiteral("Failed");
    }
    return QStringLiteral("Unknown");
}

QString inputStatusName(degoras::tracking::InputStatus status)
{
    switch (status) {
    case degoras::tracking::InputStatus::Ok: return QStringLiteral("Ok");
    case degoras::tracking::InputStatus::NoImage: return QStringLiteral("NoImage");
    case degoras::tracking::InputStatus::Finished: return QStringLiteral("Finished");
    case degoras::tracking::InputStatus::Failed: return QStringLiteral("Failed");
    }
    return QStringLiteral("Unknown");
}

QString lostCauseName(degoras::tracking::LostCause cause)
{
    switch (cause) {
    case degoras::tracking::LostCause::None: return {};
    case degoras::tracking::LostCause::TargetNotFound: return QStringLiteral("TargetNotFound");
    case degoras::tracking::LostCause::NoImage: return QStringLiteral("NoImage");
    case degoras::tracking::LostCause::SeriesInconsistent: return QStringLiteral("SeriesInconsistent");
    case degoras::tracking::LostCause::UnstableTimeout: return QStringLiteral("UnstableTimeout");
    }
    return {};
}

QString dazReasonName(degoras::calibration::DazReason reason)
{
    switch (reason) {
    case degoras::calibration::DazReason::None: return {};
    case degoras::calibration::DazReason::ElevationUnavailable: return QStringLiteral("Sin elevación");
    case degoras::calibration::DazReason::NearZenith: return QStringLiteral("Cerca del cénit");
    case degoras::calibration::DazReason::CalibrationWithheld: return QStringLiteral("Sin calibración");
    case degoras::calibration::DazReason::InvalidInput: return QStringLiteral("Entrada no válida");
    }
    return {};
}

QString calibrationStateName(degoras::calibration::CalibrationState state)
{
    switch (state) {
    case degoras::calibration::CalibrationState::Ready: return QStringLiteral("Ready");
    case degoras::calibration::CalibrationState::Missing: return QStringLiteral("Missing");
    case degoras::calibration::CalibrationState::Mismatch: return QStringLiteral("Mismatch");
    case degoras::calibration::CalibrationState::MismatchAccepted: return QStringLiteral("MismatchAccepted");
    case degoras::calibration::CalibrationState::ReferenceUnusable: return QStringLiteral("ReferenceUnusable");
    case degoras::calibration::CalibrationState::InvalidOptions: return QStringLiteral("InvalidOptions");
    }
    return QStringLiteral("Unknown");
}

QString timeQualityName(frame_source::TimeQuality q)
{
    switch (q) {
    case frame_source::TimeQuality::Measured: return QStringLiteral("Measured");
    case frame_source::TimeQuality::Estimated: return QStringLiteral("Estimated");
    case frame_source::TimeQuality::Unknown: return QStringLiteral("Unknown");
    }
    return QStringLiteral("Unknown");
}

QString laserFiringName(degoras::tracking::LaserFiringStatus st)
{
    switch (st) {
    case degoras::tracking::LaserFiringStatus::NotConfigured: return QStringLiteral("NotConfigured");
    case degoras::tracking::LaserFiringStatus::Inactive: return QStringLiteral("Inactive");
    case degoras::tracking::LaserFiringStatus::Active: return QStringLiteral("Active");
    }
    return QStringLiteral("Unknown");
}

// ---------------------------------------------------------------------------------------------------------------------
// Muestra sintética para probar la interfaz sin ficheros PNG: genera fotogramas y detecciones conocidas para ejercitar estados, modos y overlays. No es el simulador (issue 23, libs/simulator) ni detecta nada: el detector conoce de antemano dónde pinta el objetivo.

struct SimTargetState
{
    bool targetVisible = true;
    double targetX = 0.0;
    double targetY = 0.0;
    bool beamVisible = false;
    double beamTipX = 0.0;
    double beamTipY = 0.0;
    std::vector<degoras::result::StarDetection> stars;
};

SimTargetState computeSimState(std::uint64_t index, int width, int height, degoras::tracking::Mode mode)
{
    SimTargetState st;
    const double cx = (static_cast<double>(width) - 1.0) * 0.5;
    const double cy = (static_cast<double>(height) - 1.0) * 0.5;
    const double t = static_cast<double>(index) * 0.14;

    if (mode == degoras::tracking::Mode::Stars) {
        // Modo Estrellas: campo rico de 12 estrellas con deriva muy suave y estrella guía estable.
        const double driftX = 8.0 * std::sin(t * 0.25);
        const double driftY = 6.0 * std::cos(t * 0.20);
        st.targetVisible = true;
        st.targetX = cx + 28.0 + driftX;
        st.targetY = cy - 18.0 + driftY;
        st.beamVisible = false;
        st.stars = {
            {width * 0.14 + driftX, height * 0.18 + driftY, 2.3},
            {width * 0.22 + driftX, height * 0.79 + driftY, 2.5},
            {width * 0.31 + driftX, height * 0.34 + driftY, 2.1},
            {width * 0.38 + driftX, height * 0.68 + driftY, 2.4},
            {width * 0.46 + driftX, height * 0.16 + driftY, 2.2},
            {width * 0.58 + driftX, height * 0.83 + driftY, 2.6},
            {width * 0.65 + driftX, height * 0.22 + driftY, 2.3},
            {width * 0.74 + driftX, height * 0.41 + driftY, 2.5},
            {width * 0.82 + driftX, height * 0.72 + driftY, 2.2},
            {width * 0.87 + driftX, height * 0.24 + driftY, 2.4},
            {width * 0.27 + driftX, height * 0.52 + driftY, 2.3},
            {width * 0.71 + driftX, height * 0.63 + driftY, 2.1}
        };
        return st;
    }

    if (mode == degoras::tracking::Mode::Beam) {
        // Modo Haz láser: pulso intermitente (5 frames visible / 5 apagado) que retiene HELD sin pasar a Lost.
        st.targetVisible = false;
        st.beamVisible = (index % 10) < 5;
        st.beamTipX = cx + 85.0 + 18.0 * std::cos(t * 0.5);
        st.beamTipY = cy - 55.0 + 14.0 * std::sin(t * 0.4);
        return st;
    }

    // Modo Satélite: paso continuo con trayectoria amplia y pérdida temporal controlada (frames 38..48).
    const std::uint64_t cycle = index % 70;
    st.targetVisible = !(cycle >= 38 && cycle <= 48);
    st.targetX = cx + 180.0 * std::cos(t * 0.7) - 20.0;
    st.targetY = cy + 120.0 * std::sin(t * 0.55) + 10.0;

    // Haz láser secundario breve (1 de cada 4 frames)
    st.beamVisible = (index % 4) == 0;
    st.beamTipX = st.targetX + 38.0;
    st.beamTipY = st.targetY - 28.0;
    return st;
}

void drawGaussianSpot(dpot::common::Frame& img, double cx, double cy, double sigma, double peak)
{
    const int radius = static_cast<int>(std::ceil(sigma * 3.5));
    const int x0 = std::max(0, static_cast<int>(std::floor(cx)) - radius);
    const int x1 = std::min(img.width - 1, static_cast<int>(std::ceil(cx)) + radius);
    const int y0 = std::max(0, static_cast<int>(std::floor(cy)) - radius);
    const int y1 = std::min(img.height - 1, static_cast<int>(std::ceil(cy)) + radius);
    const double inv2s2 = 1.0 / (2.0 * sigma * sigma);

    for (int y = y0; y <= y1; ++y) {
        std::uint16_t* row = img.row(y);
        const double dy = static_cast<double>(y) - cy;
        for (int x = x0; x <= x1; ++x) {
            const double dx = static_cast<double>(x) - cx;
            const double add = peak * std::exp(-(dx * dx + dy * dy) * inv2s2);
            const double val = std::min(65535.0, static_cast<double>(row[x]) + add);
            row[x] = static_cast<std::uint16_t>(val);
        }
    }
}

class GuiDemoFrameSource final : public frame_source::FrameSource
{
public:
    GuiDemoFrameSource(
        int width,
        int height,
        std::uint64_t totalFrames,
        degoras::tracking::Mode mode,
        std::chrono::milliseconds framePeriod)
        : m_width(width),
          m_height(height),
          m_totalFrames(totalFrames),
          m_mode(mode),
          m_framePeriod(framePeriod)
    {
    }

    frame_source::OpenResult open() noexcept override
    {
        m_stop.store(false, std::memory_order_relaxed);
        m_index = 0;
        m_stats = {};
        m_startUtc = std::chrono::system_clock::now();

        auto info = std::make_shared<frame_source::SeriesInfo>();
        info->source_name = "sim_sfel_live";
        info->camera_id = "ASI585MC";
        info->width = m_width;
        info->height = m_height;
        info->sensor_pattern = frame_source::PixelFormat::BayerRGGB;
        info->roi_start_x = (3840 - m_width) / 2;
        info->roi_start_y = (2160 - m_height) / 2;
        info->bin = 1;
        info->acquisition_flip = frame_source::FlipMode::None;
        info->colour_format = "RAW16";
        info->frame_period = m_framePeriod;
        info->is_live = false;

        m_series = std::move(info);
        m_opened = true;
        return {true, {}, {}};
    }

    void close() noexcept override { m_opened = false; }

    std::shared_ptr<const frame_source::SeriesInfo> series_info() const noexcept override
    {
        return m_opened ? m_series : nullptr;
    }

    frame_source::ReadResult read(std::chrono::milliseconds) noexcept override
    {
        frame_source::ReadResult rr;
        if (!m_opened) {
            rr.status = frame_source::ReadStatus::Fatal;
            rr.message = "fuente sintética no abierta";
            return rr;
        }
        if (m_stop.load(std::memory_order_acquire) || m_index >= m_totalFrames) {
            rr.status = frame_source::ReadStatus::EndOfSource;
            return rr;
        }

        const std::uint64_t idx = m_index++;
        const SimTargetState sim = computeSimState(idx, m_width, m_height, m_mode);

        auto frame = std::make_shared<frame_source::Frame>();
        frame->index = idx;
        frame->image.width = m_width;
        frame->image.height = m_height;
        frame->image.bitDepth = 16;
        frame->image.px.resize(static_cast<std::size_t>(m_width) * static_cast<std::size_t>(m_height));

        // Fondo de cielo oscuro con ligera textura determinista (muy rápido).
        std::uint32_t seed = static_cast<std::uint32_t>(idx * 2654435761u + 42u);
        for (auto& px : frame->image.px) {
            seed = seed * 1664525u + 1013904223u;
            px = static_cast<std::uint16_t>(2600u + ((seed >> 20) & 0x7FFu));
        }

        for (const auto& star : sim.stars) {
            drawGaussianSpot(frame->image, star.x_px, star.y_px, 2.5, 42000.0);
        }
        if (sim.targetVisible) {
            drawGaussianSpot(frame->image, sim.targetX, sim.targetY, 3.2, 58000.0);
        }
        if (sim.beamVisible) {
            if (m_mode == degoras::tracking::Mode::Beam) {
                // Cono luminoso del haz láser desde el borde inferior derecho hasta la punta del cono.
                for (int s = 0; s <= 24; ++s) {
                    const double f = static_cast<double>(s) / 24.0;
                    const double bx = sim.beamTipX + f * 240.0;
                    const double by = sim.beamTipY + f * 180.0;
                    drawGaussianSpot(frame->image, bx, by, 3.0 + f * 9.0, 42000.0 * (1.0 - 0.55 * f));
                }
            } else {
                drawGaussianSpot(frame->image, sim.beamTipX, sim.beamTipY, 2.8, 36000.0);
            }
        }

        frame->pixel_format = m_series->sensor_pattern;
        frame->bits_per_sample = 16;
        frame->white_level = 65535;
        frame->time.utc = m_startUtc + m_framePeriod * static_cast<long long>(idx);
        frame->time.quality = frame_source::TimeQuality::Estimated;
        frame->time.basis = frame_source::TimeBasis::SessionFolder;
        frame->time.since_series_start = m_framePeriod * static_cast<long long>(idx);
        frame->series = m_series;

        ++m_stats.delivered;
        rr.status = frame_source::ReadStatus::Ok;
        rr.index = idx;
        rr.frame = std::move(frame);
        return rr;
    }

    void request_stop() noexcept override { m_stop.store(true, std::memory_order_release); }
    bool is_live() const noexcept override { return false; }
    frame_source::SourceStats stats() const noexcept override { return m_stats; }

private:
    int m_width;
    int m_height;
    std::uint64_t m_totalFrames;
    degoras::tracking::Mode m_mode;
    std::chrono::milliseconds m_framePeriod;
    std::shared_ptr<const frame_source::SeriesInfo> m_series;
    std::chrono::system_clock::time_point m_startUtc{};
    std::uint64_t m_index = 0;
    bool m_opened = false;
    std::atomic<bool> m_stop{false};
    frame_source::SourceStats m_stats{};
};

class GuiDemoDetector final : public degoras::core::TargetDetector
{
public:
    degoras::core::DetectionOutcome detect(
        const frame_source::Frame& frame,
        const degoras::core::ModeContext& context) override
    {
        const SimTargetState sim = computeSimState(frame.index, frame.image.width, frame.image.height, context.mode);
        degoras::core::DetectionOutcome out;
        out.stars = sim.stars;

        if (sim.beamVisible) {
            out.beam = degoras::core::BeamDetection{sim.beamTipX, sim.beamTipY};
        }

        if (context.mode == degoras::tracking::Mode::Beam) {
            if (sim.beamVisible) {
                out.found = true;
                out.x_px = sim.beamTipX;
                out.y_px = sim.beamTipY;
                out.fwhm_px = 2.8;
                out.peak_adu = 38500.0;
            }
        } else {
            if (sim.targetVisible) {
                out.found = true;
                out.x_px = sim.targetX;
                out.y_px = sim.targetY;
                out.fwhm_px = 3.1;
                out.peak_adu = 60500.0;
                out.saturated = false;
            }
        }

        return out;
    }
};

template <typename BaseSpinBox>
class TriangleSpinBox final : public BaseSpinBox
{
public:
    using BaseSpinBox::BaseSpinBox;

protected:
    void paintEvent(QPaintEvent* event) override
    {
        BaseSpinBox::paintEvent(event);

        QStyleOptionSpinBox opt;
        this->initStyleOption(&opt);
        const QRect upRect =
            this->style()->subControlRect(QStyle::CC_SpinBox, &opt, QStyle::SC_SpinBoxUp, this);
        const QRect downRect =
            this->style()->subControlRect(QStyle::CC_SpinBox, &opt, QStyle::SC_SpinBoxDown, this);

        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(this->isEnabled() ? QColor("#E0E0E0") : QColor("#616161"));

        auto drawTriangle = [&p](const QRect& r, bool up) {
            if (!r.isValid()) {
                return;
            }
            const QPointF c = QRectF(r).center();
            QPolygonF tri;
            if (up) {
                tri << QPointF(c.x(), c.y() - 2.6)
                    << QPointF(c.x() - 4.2, c.y() + 2.4)
                    << QPointF(c.x() + 4.2, c.y() + 2.4);
            } else {
                tri << QPointF(c.x(), c.y() + 2.6)
                    << QPointF(c.x() - 4.2, c.y() - 2.4)
                    << QPointF(c.x() + 4.2, c.y() - 2.4);
            }
            p.drawPolygon(tri);
        };

        drawTriangle(upRect, true);
        drawTriangle(downRect, false);
    }
};

} // namespace

// ---------------------------------------------------------------------------------------------------------------------

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent),
      m_controller(new degoras::gui::GuiSessionController(this))
{
    setWindowTitle(QStringLiteral("DEGORAS SLR Autocenter — Consola de Seguimiento"));
    resize(1340, 820);
    setupUi();
    applyDarkStyle();

    connect(m_controller, &degoras::gui::GuiSessionController::frameOutputReady,
            this, &MainWindow::onFrameOutputReady);
    connect(m_controller, &degoras::gui::GuiSessionController::overlayGeometryChanged,
            this, &MainWindow::onOverlayGeometryChanged);
    connect(m_controller, &degoras::gui::GuiSessionController::sessionFinished,
            this, &MainWindow::onSessionFinished);
    connect(m_controller, &degoras::gui::GuiSessionController::configurationWarning,
            this, &MainWindow::onConfigurationWarning);

    updateSessionControls(false);
}

MainWindow::~MainWindow()
{
    if (m_controller) {
        m_controller->stop();
    }
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (m_controller) {
        m_controller->stop();
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::setupUi()
{
    auto* central = new QWidget(this);
    setCentralWidget(central);

    auto* mainLayout = new QVBoxLayout(central);
    mainLayout->setSpacing(8);

    // --- Barra superior (2 filas compactas) ---
    auto* topBar = new QFrame(central);
    topBar->setObjectName(QStringLiteral("topBar"));
    auto* topOuter = new QVBoxLayout(topBar);
    topOuter->setSpacing(6);
    topOuter->setContentsMargins(10, 8, 10, 8);

    // Fila 1: Fuente, Carpeta, Ritmo, Modo, Referencia
    auto* row1 = new QHBoxLayout();
    row1->setSpacing(8);

    row1->addWidget(new QLabel(QStringLiteral("Fuente:"), topBar));
    m_comboFuente = new QComboBox(topBar);
    m_comboFuente->addItems({
        QStringLiteral("Muestra Sintética"),
        QStringLiteral("Carpeta PNG (ASICap)")
    });
    row1->addWidget(m_comboFuente);

    m_btnExaminar = new QPushButton(QStringLiteral("Examinar PNG..."), topBar);
    m_btnExaminar->setEnabled(false);
    row1->addWidget(m_btnExaminar);

    row1->addWidget(new QLabel(QStringLiteral("Ritmo:"), topBar));
    m_comboRitmo = new QComboBox(topBar);
    m_comboRitmo->addItems({
        QStringLiteral("Realtime"),
        QStringLiteral("Fast")
    });
    row1->addWidget(m_comboRitmo);

    row1->addWidget(new QLabel(QStringLiteral("Periodo:"), topBar));
    m_spinPeriodoMs = new TriangleSpinBox<QSpinBox>(topBar);
    m_spinPeriodoMs->setRange(10, 5000);
    m_spinPeriodoMs->setSingleStep(10);
    m_spinPeriodoMs->setValue(160);
    m_spinPeriodoMs->setSuffix(QStringLiteral(" ms"));
    m_spinPeriodoMs->setButtonSymbols(QAbstractSpinBox::UpDownArrows);
    m_spinPeriodoMs->setFixedWidth(104);
    m_spinPeriodoMs->setToolTip(QStringLiteral("Periodo entre fotogramas en Realtime (285 ms RASA, 240 ms SFEL)"));
    row1->addWidget(m_spinPeriodoMs);

    row1->addWidget(new QLabel(QStringLiteral("Modo:"), topBar));
    m_rbSatelite = new QRadioButton(QStringLiteral("Satélite"), topBar);
    m_rbEstrellas = new QRadioButton(QStringLiteral("Estrellas"), topBar);
    m_rbHaz = new QRadioButton(QStringLiteral("Haz láser"), topBar);
    m_rbSatelite->setChecked(true);
    row1->addWidget(m_rbSatelite);
    row1->addWidget(m_rbEstrellas);
    row1->addWidget(m_rbHaz);

    row1->addWidget(new QLabel(QStringLiteral("Referencia:"), topBar));
    m_comboRef = new QComboBox(topBar);
    m_comboRef->addItems({
        QStringLiteral("sensor_center"),
        QStringLiteral("field_stop"),
        QStringLiteral("receiver_axis"),
        QStringLiteral("frame_center"),
        QStringLiteral("manual")
    });
    row1->addWidget(m_comboRef);
    row1->addStretch();
    topOuter->addLayout(row1);

    // Fila 2: Ref. manual, Montura en tránsito, Auto-contraste, Offsets, Acciones de sesión
    auto* row2 = new QHBoxLayout();
    row2->setSpacing(8);

    m_btnRefManual = new QPushButton(QStringLiteral("Marcar Ref. Manual"), topBar);
    row2->addWidget(m_btnRefManual);

    m_chkMonturaTransito = new QCheckBox(QStringLiteral("Montura en tránsito"), topBar);
    row2->addWidget(m_chkMonturaTransito);

    m_chkAutoStretch = new QCheckBox(QStringLiteral("Auto-contraste"), topBar);
    row2->addWidget(m_chkAutoStretch);

    auto makeOffsetSpin = [topBar]() {
        auto* sp = new TriangleSpinBox<QDoubleSpinBox>(topBar);
        sp->setRange(-300.0, 300.0);
        sp->setSingleStep(1.0);
        sp->setDecimals(1);
        sp->setSuffix(QStringLiteral("\""));
        sp->setButtonSymbols(QAbstractSpinBox::UpDownArrows);
        sp->setFixedWidth(96);
        return sp;
    };

    row2->addWidget(new QLabel(QStringLiteral("C-SPAD ΔAz/ΔEl:"), topBar));
    m_spinCspadAz = makeOffsetSpin();
    m_spinCspadEl = makeOffsetSpin();
    row2->addWidget(m_spinCspadAz);
    row2->addWidget(m_spinCspadEl);

    row2->addWidget(new QLabel(QStringLiteral("Haz ΔAz/ΔEl:"), topBar));
    m_spinBeamAimAz = makeOffsetSpin();
    m_spinBeamAimEl = makeOffsetSpin();
    row2->addWidget(m_spinBeamAimAz);
    row2->addWidget(m_spinBeamAimEl);

    row2->addStretch();

    m_btnIniciar = new QPushButton(QStringLiteral("▶ Iniciar"), topBar);
    m_btnIniciar->setObjectName(QStringLiteral("btnIniciar"));
    m_btnDetener = new QPushButton(QStringLiteral("■ Detener"), topBar);
    m_btnDetener->setObjectName(QStringLiteral("btnDetener"));
    m_btnReiniciar = new QPushButton(QStringLiteral("↺ Reiniciar"), topBar);
    auto* btnAcerca = new QPushButton(QStringLiteral("Acerca de"), topBar);

    row2->addWidget(m_btnIniciar);
    row2->addWidget(m_btnDetener);
    row2->addWidget(m_btnReiniciar);
    row2->addWidget(btnAcerca);
    topOuter->addLayout(row2);

    mainLayout->addWidget(topBar);

    // --- Zona central (70 % visor + 30 % panel lateral) ---
    auto* centerLayout = new QHBoxLayout();
    centerLayout->setSpacing(10);

    m_canvas = new OverlayCanvasWidget(central);
    centerLayout->addWidget(m_canvas, 7);

    auto* sideLayout = new QVBoxLayout();
    sideLayout->setSpacing(8);

    // Bloque 1: Estado del seguimiento
    auto* grpEstado = new QGroupBox(QStringLiteral("ESTADO DEL SEGUIMIENTO"), central);
    auto* layEstado = new QVBoxLayout(grpEstado);
    m_lblBadgeEstado = new QLabel(QStringLiteral("DETENIDO — LISTO PARA INICIAR"), grpEstado);
    m_lblBadgeEstado->setObjectName(QStringLiteral("lblBadgeEstado"));
    m_lblBadgeEstado->setAlignment(Qt::AlignCenter);
    m_lblBadgeEstado->setWordWrap(true);
    layEstado->addWidget(m_lblBadgeEstado);

    m_lblSesionInput = new QLabel(QStringLiteral("Sesión: --  |  Input: --"), grpEstado);
    m_lblMontura = new QLabel(QStringLiteral("Montura: NotConfigured"), grpEstado);
    m_lblDescartados = new QLabel(QStringLiteral("Descartados (Realtime): 0"), grpEstado);
    layEstado->addWidget(m_lblSesionInput);
    layEstado->addWidget(m_lblMontura);
    layEstado->addWidget(m_lblDescartados);
    sideLayout->addWidget(grpEstado);

    // Bloque 2: Vector de desvío
    auto* grpVector = new QGroupBox(QStringLiteral("VECTOR DE DESVÍO"), central);
    auto* formVector = new QFormLayout(grpVector);
    m_lblFrescura = new QLabel(QStringLiteral("--"), grpVector);
    m_lblFrescura->setObjectName(QStringLiteral("lblFrescura"));
    m_lblDesvioPx = new QLabel(QStringLiteral("--"), grpVector);
    m_lblTituloCentroide = new QLabel(QStringLiteral("Centroide:"), grpVector);
    m_lblCentroide = new QLabel(QStringLiteral("--"), grpVector);
    m_lblDazCosEl = new QLabel(QStringLiteral("--"), grpVector);
    m_lblDel = new QLabel(QStringLiteral("--"), grpVector);
    m_lblDazEncoder = new QLabel(QStringLiteral("--"), grpVector);
    formVector->addRow(QStringLiteral("Frescura:"), m_lblFrescura);
    formVector->addRow(QStringLiteral("Desvío (px):"), m_lblDesvioPx);
    formVector->addRow(m_lblTituloCentroide, m_lblCentroide);
    formVector->addRow(QStringLiteral("dAz·cos(El):"), m_lblDazCosEl);
    formVector->addRow(QStringLiteral("dEl:"), m_lblDel);
    formVector->addRow(QStringLiteral("dAz (encoder):"), m_lblDazEncoder);
    sideLayout->addWidget(grpVector);

    // Bloque 3: Calibración y métricas
    auto* grpMetricas = new QGroupBox(QStringLiteral("CALIBRACIÓN Y MÉTRICAS"), central);
    auto* formMetricas = new QFormLayout(grpMetricas);
    m_lblCalibracion = new QLabel(QStringLiteral("--"), grpMetricas);
    m_lblRefActiva = new QLabel(QStringLiteral("sensor_center"), grpMetricas);
    m_lblRefActiva->setWordWrap(true);
    m_lblFwhm = new QLabel(QStringLiteral("--"), grpMetricas);
    m_lblPicoSat = new QLabel(QStringLiteral("--"), grpMetricas);
    m_lblHaz = new QLabel(QStringLiteral("--"), grpMetricas);
    m_lblEstrellas = new QLabel(QStringLiteral("--"), grpMetricas);
    formMetricas->addRow(QStringLiteral("Calibración:"), m_lblCalibracion);
    formMetricas->addRow(QStringLiteral("Referencia:"), m_lblRefActiva);
    formMetricas->addRow(QStringLiteral("FWHM:"), m_lblFwhm);
    formMetricas->addRow(QStringLiteral("Pico / Sat.:"), m_lblPicoSat);
    formMetricas->addRow(QStringLiteral("Haz láser:"), m_lblHaz);
    formMetricas->addRow(QStringLiteral("Estrellas campo:"), m_lblEstrellas);
    sideLayout->addWidget(grpMetricas);

    sideLayout->addStretch();
    centerLayout->addLayout(sideLayout, 3);
    mainLayout->addLayout(centerLayout, 1);

    // --- Barra inferior ---
    auto* bottomBar = new QFrame(central);
    bottomBar->setObjectName(QStringLiteral("bottomBar"));
    auto* bottomLayout = new QHBoxLayout(bottomBar);
    m_lblTelemetria = new QLabel(QStringLiteral("Cámara: --  |  Frame #--  |  Sin sesión activa"), bottomBar);
    m_lblAvisos = new QLabel(QStringLiteral("Avisos: Ninguno"), bottomBar);
    m_lblAvisos->setWordWrap(true);
    bottomLayout->addWidget(m_lblTelemetria, 1);
    bottomLayout->addWidget(m_lblAvisos, 1);
    mainLayout->addWidget(bottomBar);

    // Conexiones de controles
    connect(m_comboFuente, qOverload<int>(&QComboBox::currentIndexChanged), this, &MainWindow::onSourceTypeChanged);
    connect(m_btnExaminar, &QPushButton::clicked, this, &MainWindow::onBrowsePngClicked);
    connect(m_btnIniciar, &QPushButton::clicked, this, &MainWindow::onStartClicked);
    connect(m_btnDetener, &QPushButton::clicked, this, &MainWindow::onStopClicked);
    connect(m_btnReiniciar, &QPushButton::clicked, this, &MainWindow::onResetClicked);
    connect(m_rbSatelite, &QRadioButton::toggled, this, &MainWindow::onModeChanged);
    connect(m_rbEstrellas, &QRadioButton::toggled, this, &MainWindow::onModeChanged);
    connect(m_rbHaz, &QRadioButton::toggled, this, &MainWindow::onModeChanged);
    connect(m_comboRef, &QComboBox::currentTextChanged, this, &MainWindow::onReferenceChanged);
    connect(m_btnRefManual, &QPushButton::clicked, this, &MainWindow::onManualRefClicked);
    connect(m_canvas, &OverlayCanvasWidget::manualReferencePicked, this, &MainWindow::onManualRefPicked);
    connect(m_chkMonturaTransito, &QCheckBox::toggled, this, &MainWindow::onMountTransitToggled);
    connect(m_chkAutoStretch, &QCheckBox::toggled, this, &MainWindow::onAutoStretchToggled);
    m_periodDebounceTimer = new QTimer(this);
    m_periodDebounceTimer->setSingleShot(true);
    m_periodDebounceTimer->setInterval(350);
    connect(m_periodDebounceTimer, &QTimer::timeout, this, [this]() {
        if (m_sessionActive) {
            onStartClicked();
        }
    });
    connect(m_spinPeriodoMs, qOverload<int>(&QSpinBox::valueChanged), this, [this](int) {
        if (m_sessionActive) {
            m_periodDebounceTimer->start();
        }
    });

    connect(m_spinCspadAz, qOverload<double>(&QDoubleSpinBox::valueChanged), this, &MainWindow::onCspadOffsetChanged);
    connect(m_spinCspadEl, qOverload<double>(&QDoubleSpinBox::valueChanged), this, &MainWindow::onCspadOffsetChanged);
    connect(btnAcerca, &QPushButton::clicked, this, &MainWindow::onAboutClicked);
}

degoras::tracking::Mode MainWindow::selectedMode() const
{
    if (m_rbEstrellas->isChecked()) {
        return degoras::tracking::Mode::Stars;
    }
    if (m_rbHaz->isChecked()) {
        return degoras::tracking::Mode::Beam;
    }
    return degoras::tracking::Mode::Satellite;
}

frame_source::PaceMode MainWindow::selectedPaceMode() const
{
    return (m_comboRitmo->currentIndex() == 1)
        ? frame_source::PaceMode::Fast
        : frame_source::PaceMode::Realtime;
}

degoras::calibration::BindOptions MainWindow::currentBindOptions() const
{
    degoras::calibration::BindOptions opts;
    opts.reference = m_comboRef->currentText().toStdString();
    if (opts.reference == "manual" && m_manualRefPx.has_value()) {
        opts.manual_reference = m_manualRefPx;
    }
    const double cspadAz = m_spinCspadAz->value();
    const double cspadEl = m_spinCspadEl->value();
    if (cspadAz != 0.0 || cspadEl != 0.0) {
        opts.cspad_offset_arcsec = std::make_pair(cspadAz, cspadEl);
    }
    return opts;
}

QString MainWindow::defaultCalibrationJsonPath()
{
    const std::filesystem::path cwdCandidate = std::filesystem::current_path() / "config" / "calibration.json";
    if (std::filesystem::exists(cwdCandidate)) {
        return QString::fromStdString(cwdCandidate.string());
    }
    const std::filesystem::path appDir = QCoreApplication::applicationDirPath().toStdString();
    std::filesystem::path probe = appDir;
    for (int depth = 0; depth < 6; ++depth) {
        const auto candidate = probe / "config" / "calibration.json";
        if (std::filesystem::exists(candidate)) {
            return QString::fromStdString(candidate.string());
        }
        if (!probe.has_parent_path() || probe.parent_path() == probe) {
            break;
        }
        probe = probe.parent_path();
    }
    return QStringLiteral("config/calibration.json");
}

void MainWindow::onSourceTypeChanged(int index)
{
    const bool isPng = (index == 1);
    m_btnExaminar->setEnabled(isPng);
    if (!isPng) {
        m_spinPeriodoMs->setValue(160);
    } else {
        if (m_pngDirectory.isEmpty()) {
            m_btnExaminar->setText(QStringLiteral("Examinar PNG..."));
            m_spinPeriodoMs->setValue(285);
        }
    }
}

void MainWindow::onBrowsePngClicked()
{
    const QString dir = QFileDialog::getExistingDirectory(
        this,
        QStringLiteral("Seleccionar carpeta de secuencia PNG (ASICap)"),
        m_pngDirectory.isEmpty() ? QCoreApplication::applicationDirPath() : m_pngDirectory);
    if (!dir.isEmpty()) {
        m_pngDirectory = dir;
        const QString folderName = QFileInfo(dir).fileName();
        m_btnExaminar->setText(folderName.isEmpty() ? dir : folderName);
        m_btnExaminar->setToolTip(dir);

        // Valores orientativos del ROA (plan-issues.md issue 23): 240 ms SFEL, 285 ms RASA.
        if (dir.contains(QStringLiteral("SFEL"), Qt::CaseInsensitive) ||
            dir.contains(QStringLiteral("ASI585"), Qt::CaseInsensitive)) {
            m_spinPeriodoMs->setValue(240);
        } else if (dir.contains(QStringLiteral("RASA"), Qt::CaseInsensitive) ||
                   dir.contains(QStringLiteral("ASI2600"), Qt::CaseInsensitive)) {
            m_spinPeriodoMs->setValue(285);
        }
    }
}

bool MainWindow::startGuiDemoSession()
{
    degoras::calibration::CalibrationSet calSet;
    const QString calPath = defaultCalibrationJsonPath();
    auto loadRes = degoras::calibration::CalibrationSet::load_file(QFile::encodeName(calPath).toStdString());
    for (const auto& w : loadRes.warnings) {
        onConfigurationWarning(QString::fromStdString("Calibración [" + w.where + "]: " + w.message));
    }
    for (const auto& e : loadRes.errors) {
        onConfigurationWarning(QString::fromStdString("Error calibración [" + e.where + "]: " + e.message));
    }
    if (loadRes.set.has_value()) {
        calSet = std::move(*loadRes.set);
    }

    const auto mode = selectedMode();
    const auto periodMs = std::chrono::milliseconds(m_spinPeriodoMs->value());
    auto rawSource = std::make_unique<GuiDemoFrameSource>(1200, 1040, 210, mode, periodMs);
    auto pacedSource = std::make_unique<frame_source::PacedSource>(
        std::move(rawSource), selectedPaceMode(), 1.0);

    auto manualMount = degoras::mount_signal::make_manual_mount();
    if (manualMount.control) {
        manualMount.control->set_active(m_chkMonturaTransito->isChecked());
    }

    degoras::core::PipelineConfig cfg;
    cfg.source = std::move(pacedSource);
    cfg.calibration = std::move(calSet);
    cfg.bind_options = currentBindOptions();
    cfg.detector = std::make_unique<GuiDemoDetector>();
    cfg.mount = std::move(manualMount.signal);
    cfg.mode = selectedMode();
    cfg.params = degoras::tracking::Params::defaults(cfg.mode);
    cfg.aim_offset = {m_spinBeamAimAz->value(), m_spinBeamAimEl->value()};
    // Elevación simulada (45°) para mostrar dAz (encoder) junto a dAz·cos(El) en la demo.
    cfg.elevation = degoras::calibration::Elevation{45.0 * kPi / 180.0, degoras::calibration::ElevationSource::Manual};

    m_controller->setAutoStretchImage(m_chkAutoStretch->isChecked());
    return m_controller->startCustomSession(std::move(cfg), std::move(manualMount.control));
}

void MainWindow::onStartClicked()
{
    if (m_periodDebounceTimer) {
        m_periodDebounceTimer->stop();
    }
    m_configWarnings.clear();
    m_canvas->clearTrajectory();

    bool started = false;
    if (m_comboFuente->currentIndex() == 0) {
        started = startGuiDemoSession();
    } else {
        if (m_pngDirectory.isEmpty()) {
            onBrowsePngClicked();
            if (m_pngDirectory.isEmpty()) {
                return;
            }
        }
        degoras::gui::GuiSessionConfig cfg;
        cfg.png_directory = QFile::encodeName(m_pngDirectory).toStdString();
        cfg.calibration_json_path = QFile::encodeName(defaultCalibrationJsonPath()).toStdString();
        cfg.pace_mode = selectedPaceMode();
        cfg.frame_period = std::chrono::milliseconds(m_spinPeriodoMs->value());
        cfg.mode = selectedMode();
        cfg.bind_options = currentBindOptions();
        cfg.aim_offset = {m_spinBeamAimAz->value(), m_spinBeamAimEl->value()};
        cfg.enable_manual_mount = true;
        cfg.auto_stretch_image = m_chkAutoStretch->isChecked();
        started = m_controller->startPngSession(cfg);
        if (started) {
            m_controller->setMountTransitActive(m_chkMonturaTransito->isChecked());
        }
    }

    updateSessionControls(started);
}

void MainWindow::onStopClicked()
{
    if (m_periodDebounceTimer) {
        m_periodDebounceTimer->stop();
    }
    m_controller->stop();
    updateSessionControls(false);
}

void MainWindow::onResetClicked()
{
    // Reiniciar vuelve al inicio de la serie, limpia la trayectoria amarilla y pone los contadores a cero (interfaz_qt.md §6.1).
    onStartClicked();
}

void MainWindow::onModeChanged(bool checked)
{
    if (!checked) {
        return;
    }
    // El modo define los parámetros del pipeline y el detector: si hay sesión en marcha, se reinicia en el nuevo modo.
    if (m_sessionActive) {
        onStartClicked();
    }
}

void MainWindow::onReferenceChanged(const QString& refName)
{
    if (refName == QStringLiteral("manual") && !m_manualRefPx.has_value()) {
        m_canvas->setManualClickEnabled(true);
        m_lblRefActiva->setText(QStringLiteral("Haz clic sobre la imagen para fijar manual..."));
        return;
    }
    m_controller->setBindOptions(currentBindOptions());
}

void MainWindow::onManualRefClicked()
{
    m_canvas->setManualClickEnabled(true);
    m_lblRefActiva->setText(QStringLiteral("Haz clic sobre la imagen..."));
}

void MainWindow::onManualRefPicked(const QPointF& imgPt)
{
    m_manualRefPx = std::make_pair(imgPt.x(), imgPt.y());
    {
        const QSignalBlocker blocker(m_comboRef);
        m_comboRef->setCurrentText(QStringLiteral("manual"));
    }
    m_controller->setBindOptions(currentBindOptions());
    m_lblRefActiva->setText(QStringLiteral("manual (%1, %2) (Manual)")
                                .arg(imgPt.x(), 0, 'f', 1)
                                .arg(imgPt.y(), 0, 'f', 1));
}

void MainWindow::onMountTransitToggled(bool active)
{
    // Llamada directa a ManualControl::set_active() sin pasar por la cola de órdenes de core (interfaz_qt.md §1.3).
    m_controller->setMountTransitActive(active);
}

void MainWindow::onAutoStretchToggled(bool enabled)
{
    m_controller->setAutoStretchImage(enabled);
}

void MainWindow::onCspadOffsetChanged()
{
    m_controller->setBindOptions(currentBindOptions());
}

void MainWindow::onAboutClicked()
{
    QMessageBox::about(
        this,
        QStringLiteral("Acerca de DEGORAS SLR Autocenter"),
        QStringLiteral(
            "<b>DEGORAS SLR Autocenter</b> — Consola de Seguimiento Qt Widgets<br><br>"
            "Licencia del proyecto: <b>GPL-3.0-or-later</b> (incluye librería <i>dpot</i> del ROA).<br>"
            "Componentes adicionales bajo <b>MPL-2.0</b> (<i>faster-astap</i>) y <b>MIT</b>.<br>"
            "Atribución de catálogo estelar: <i>IAU Working Group on Star Names (WGSN)</i> — catálogo <b>IAU-CSN</b>."));
}

void MainWindow::onFrameOutputReady(const QImage& image, const degoras::result::FrameResult& result)
{
    m_canvas->setFrameOutput(image, result, m_controller->latestSourceFrameSize());
    updateStatusBadge(result);
    updateVectorPanel(result);
    updateCalibrationPanel(result);
    updateBottomBar(result);
}

void MainWindow::onOverlayGeometryChanged(const degoras::gui::SessionOverlayGeometry& geometry)
{
    m_canvas->setOverlayGeometry(geometry);
}

void MainWindow::onSessionFinished(degoras::tracking::SessionState finalState, const QString& failureMessage)
{
    updateSessionControls(false);
    if (finalState == degoras::tracking::SessionState::Failed && !failureMessage.isEmpty()) {
        onConfigurationWarning(QStringLiteral("Fallo de sesión: %1").arg(failureMessage));
    }
}

void MainWindow::onConfigurationWarning(const QString& message)
{
    if (!m_configWarnings.contains(message)) {
        m_configWarnings.append(message);
    }
    m_lblAvisos->setText(QStringLiteral("Avisos: %1").arg(m_configWarnings.join(QStringLiteral(" · "))));
    m_lblAvisos->setStyleSheet(QStringLiteral("color: #FFB74D; font-weight: bold;"));
}

void MainWindow::updateSessionControls(bool running)
{
    m_sessionActive = running;
    m_btnIniciar->setEnabled(!running);
    m_btnDetener->setEnabled(running);
    m_comboFuente->setEnabled(!running);
    m_comboRitmo->setEnabled(!running);
    m_btnExaminar->setEnabled(!running && m_comboFuente->currentIndex() == 1);
    m_spinPeriodoMs->setEnabled(true);
    m_spinBeamAimAz->setEnabled(!running);
    m_spinBeamAimEl->setEnabled(!running);
}

void MainWindow::updateStatusBadge(const degoras::result::FrameResult& result)
{
    QString text;
    QString style;

    switch (result.track_state) {
    case degoras::tracking::TrackState::Searching:
        text = QStringLiteral("BUSCANDO OBJETIVO (%1)").arg(result.counters.confirm_count);
        style = QStringLiteral(
            "background-color: #1976D2; color: #FFFFFF; border-radius: 6px; padding: 10px; font-weight: bold;");
        break;
    case degoras::tracking::TrackState::Tracking:
        if (result.vector.has_value() && result.vector->freshness == degoras::tracking::Freshness::Held) {
            text = QStringLiteral("⏸ SIGUIENDO (RETENIDO · miss %1)").arg(result.counters.miss_count);
            style = QStringLiteral(
                "background-color: #2E7D32; color: #FFFFFF; border: 2px solid #FFB300; "
                "border-radius: 6px; padding: 8px; font-weight: bold;");
        } else {
            text = QStringLiteral("● SIGUIENDO (%1 · ACTIVO)").arg(modeName(result.mode).toUpper());
            style = QStringLiteral(
                "background-color: #2E7D32; color: #FFFFFF; border-radius: 6px; padding: 10px; font-weight: bold;");
        }
        break;
    case degoras::tracking::TrackState::Unstable: {
        QStringList causes;
        for (const auto& c : result.unstable_causes) {
            causes.append(QString::fromStdString(c));
        }
        text = causes.isEmpty()
            ? QStringLiteral("⚠ INESTABLE")
            : QStringLiteral("⚠ INESTABLE (%1)").arg(causes.join(QStringLiteral(", ")));
        style = QStringLiteral(
            "background-color: #EF6C00; color: #FFFFFF; border-radius: 6px; padding: 10px; font-weight: bold;");
        break;
    }
    case degoras::tracking::TrackState::Lost: {
        const QString cause = lostCauseName(result.lost_cause);
        text = cause.isEmpty()
            ? QStringLiteral("✖ PERDIDO")
            : QStringLiteral("✖ PERDIDO (%1)").arg(cause);
        style = QStringLiteral(
            "background-color: #C62828; color: #FFFFFF; border-radius: 6px; padding: 10px; font-weight: bold;");
        break;
    }
    }

    m_lblBadgeEstado->setText(text);
    m_lblBadgeEstado->setStyleSheet(style);

    m_lblSesionInput->setText(QStringLiteral("Sesión: %1  |  Input: %2")
                                  .arg(sessionStateName(result.session_state), inputStatusName(result.input_status)));

    if (result.mount_link_lost) {
        m_lblMontura->setText(QStringLiteral("Montura: Enlace perdido ⚠"));
        m_lblMontura->setStyleSheet(QStringLiteral("color: #FF5252; font-weight: bold;"));
    } else if (result.mount_signal == degoras::tracking::MountSignalStatus::Active) {
        m_lblMontura->setText(QStringLiteral("Montura: Active (En tránsito)"));
        m_lblMontura->setStyleSheet(QStringLiteral("color: #FFB74D; font-weight: bold;"));
    } else if (result.mount_signal == degoras::tracking::MountSignalStatus::Inactive) {
        m_lblMontura->setText(QStringLiteral("Montura: Inactive (Enlace OK)"));
        m_lblMontura->setStyleSheet(QStringLiteral("color: #81C784;"));
    } else {
        m_lblMontura->setText(QStringLiteral("Montura: NotConfigured"));
        m_lblMontura->setStyleSheet(QStringLiteral("color: #B0B0B0;"));
    }

    m_lblDescartados->setText(QStringLiteral("Descartados (Realtime): %1").arg(result.counters.dropped));
    m_lblDescartados->setStyleSheet(
        result.counters.dropped > 0
            ? QStringLiteral("color: #FFB74D; font-weight: bold;")
            : QStringLiteral("color: #E0E0E0;"));
}

void MainWindow::updateVectorPanel(const degoras::result::FrameResult& result)
{
    m_lblTituloCentroide->setText(
        result.mode == degoras::tracking::Mode::Beam
            ? QStringLiteral("Punta haz:")
            : QStringLiteral("Centroide:"));

    if (!result.vector.has_value()) {
        m_lblFrescura->setText(QStringLiteral("--"));
        m_lblFrescura->setStyleSheet(QStringLiteral("color: #9E9E9E;"));
        m_lblDesvioPx->setText(QStringLiteral("--"));
        m_lblCentroide->setText(QStringLiteral("--"));
        m_lblDazCosEl->setText(QStringLiteral("--"));
        m_lblDel->setText(QStringLiteral("--"));
        m_lblDazEncoder->setText(QStringLiteral("--"));
        return;
    }

    const auto& v = *result.vector;
    if (v.freshness == degoras::tracking::Freshness::Fresh) {
        m_lblFrescura->setText(QStringLiteral("FRESH (frame #%1 · 0 fr)").arg(v.source_frame_index));
        m_lblFrescura->setStyleSheet(QStringLiteral("color: #00E676; font-weight: bold;"));
    } else {
        QString held = QStringLiteral("HELD (hace %1 fr").arg(v.age_frames);
        if (v.age_s.has_value()) {
            held += QStringLiteral(" / %1 s").arg(*v.age_s, 0, 'f', 1);
        }
        held += QStringLiteral(" · origen #%1)").arg(v.source_frame_index);
        m_lblFrescura->setText(held);
        m_lblFrescura->setStyleSheet(QStringLiteral("color: #FFB74D; font-weight: bold;"));
    }

    m_lblDesvioPx->setText(QStringLiteral("dx: %1 px  |  dy: %2 px")
                               .arg(v.dx_px, 0, 'f', 2)
                               .arg(v.dy_px, 0, 'f', 2));
    m_lblCentroide->setText(QStringLiteral("(%1, %2) px")
                                .arg(v.centroid_x_px, 0, 'f', 1)
                                .arg(v.centroid_y_px, 0, 'f', 1));

    const QString warnPrefix = v.arcsec_unreliable ? QStringLiteral("⚠ ") : QString{};
    const QString farSuffix = v.far_from_center ? QStringLiteral(" (lejos del centro)") : QString{};
    const QString skyStyle = v.arcsec_unreliable
        ? QStringLiteral("color: #FFB74D; font-weight: bold;")
        : QStringLiteral("color: #E0E0E0;");

    m_lblDazCosEl->setText(
        v.dAzCosEl_arcsec.has_value()
            ? QStringLiteral("%1%2\"%3").arg(warnPrefix).arg(*v.dAzCosEl_arcsec, 0, 'f', 2).arg(farSuffix)
            : QStringLiteral("N/D"));
    m_lblDazCosEl->setStyleSheet(skyStyle);

    m_lblDel->setText(
        v.dEl_arcsec.has_value()
            ? QStringLiteral("%1%2\"").arg(warnPrefix).arg(*v.dEl_arcsec, 0, 'f', 2)
            : QStringLiteral("N/D"));
    m_lblDel->setStyleSheet(skyStyle);

    if (v.dAz_arcsec.has_value()) {
        m_lblDazEncoder->setText(QStringLiteral("%1%2\"").arg(warnPrefix).arg(*v.dAz_arcsec, 0, 'f', 2));
        m_lblDazEncoder->setStyleSheet(skyStyle);
    } else {
        const QString reason = dazReasonName(v.daz_reason);
        m_lblDazEncoder->setText(reason.isEmpty()
                                     ? QStringLiteral("N/D")
                                     : QStringLiteral("N/D (%1)").arg(reason));
        m_lblDazEncoder->setStyleSheet(QStringLiteral("color: #B0B0B0;"));
    }
}

void MainWindow::updateCalibrationPanel(const degoras::result::FrameResult& result)
{
    QString calTxt = calibrationStateName(result.calibration_state);
    if (result.calibration_provisional) {
        calTxt += QStringLiteral(" (Provisional)");
    }
    m_lblCalibracion->setText(calTxt);
    m_lblCalibracion->setStyleSheet(
        result.calibration_state == degoras::calibration::CalibrationState::Ready
            ? QStringLiteral("color: #81C784;")
            : QStringLiteral("color: #FFB74D; font-weight: bold;"));

    QString refTag;
    if (result.reference.status == degoras::calibration::ParamStatus::Assumed) {
        refTag = QStringLiteral(" (Supuesto)");
    } else if (result.reference.origin == degoras::calibration::ReferenceOrigin::Json) {
        refTag = QStringLiteral(" (Inicial JSON)");
    } else if (result.reference.origin == degoras::calibration::ReferenceOrigin::Session) {
        refTag = QStringLiteral(" (Sesión)");
    } else if (result.reference.origin == degoras::calibration::ReferenceOrigin::Manual) {
        refTag = QStringLiteral(" (Manual)");
    }

    QString refTxt = QStringLiteral("%1 (%2, %3)%4")
                         .arg(QString::fromStdString(result.reference.name))
                         .arg(result.reference.x_px, 0, 'f', 1)
                         .arg(result.reference.y_px, 0, 'f', 1)
                         .arg(refTag);
    if (result.reference.requested_name.has_value()) {
        refTxt += QStringLiteral(" [pedida: %1]")
                      .arg(QString::fromStdString(*result.reference.requested_name));
    }
    m_lblRefActiva->setText(refTxt);

    if (result.target_metrics.has_value()) {
        const auto& m = *result.target_metrics;
        if (m.fwhm_px.has_value()) {
            QString fwhm = QStringLiteral("%1 px").arg(*m.fwhm_px, 0, 'f', 2);
            if (m.fwhm_arcsec.has_value()) {
                fwhm += QStringLiteral(" (%1\")").arg(*m.fwhm_arcsec, 0, 'f', 2);
            }
            m_lblFwhm->setText(fwhm);
        } else {
            m_lblFwhm->setText(QStringLiteral("--"));
        }

        const QString peakStr = m.peak_adu.has_value()
            ? QStringLiteral("%1 ADU").arg(*m.peak_adu, 0, 'f', 0)
            : QStringLiteral("--");
        m_lblPicoSat->setText(QStringLiteral("%1  |  Sat: %2")
                                  .arg(peakStr, m.saturated ? QStringLiteral("SÍ ⚠") : QStringLiteral("No")));
        m_lblPicoSat->setStyleSheet(
            m.saturated
                ? QStringLiteral("color: #FF5252; font-weight: bold;")
                : QStringLiteral("color: #E0E0E0;"));
    } else {
        m_lblFwhm->setText(QStringLiteral("--"));
        m_lblPicoSat->setText(QStringLiteral("--"));
        m_lblPicoSat->setStyleSheet(QStringLiteral("color: #E0E0E0;"));
    }

    const QString beamSeenStr = result.laser_beam.beam_seen
        ? QStringLiteral("Visto (%1, %2)")
              .arg(result.laser_beam.tip_x_px.value_or(0.0), 0, 'f', 1)
              .arg(result.laser_beam.tip_y_px.value_or(0.0), 0, 'f', 1)
        : QStringLiteral("No visto");
    m_lblHaz->setText(QStringLiteral("%1  |  Disparo: %2")
                          .arg(beamSeenStr, laserFiringName(result.laser_firing)));

    m_lblEstrellas->setText(QString::number(result.stars.size()));
}

void MainWindow::updateBottomBar(const degoras::result::FrameResult& result)
{
    const QString cam = result.camera_id.empty()
        ? QStringLiteral("Desconocida")
        : QString::fromStdString(result.camera_id);
    const QString utc = result.timestamp_utc.has_value()
        ? QString::fromStdString(*result.timestamp_utc)
        : QStringLiteral("--");

    m_lblTelemetria->setText(QStringLiteral("Cámara: %1  |  Frame #%2  |  %3 (%4)")
                                 .arg(cam)
                                 .arg(result.frame_index)
                                 .arg(utc, timeQualityName(result.time_quality)));

    QStringList alerts = m_configWarnings;
    if (result.mount_link_lost) {
        alerts.append(QStringLiteral("Enlace de montura perdido"));
    }
    if (result.jump_check == degoras::tracking::JumpCheck::Disabled) {
        alerts.append(QStringLiteral("jump_check = Disabled"));
    }
    if (result.calibration_state == degoras::calibration::CalibrationState::Missing) {
        alerts.append(QStringLiteral("Calibración Missing (solo píxeles)"));
    }
    if (result.vector.has_value() && result.vector->arcsec_unreliable) {
        alerts.append(QStringLiteral("arcsec_unreliable"));
    }
    if (result.vector.has_value() && result.vector->far_from_center) {
        alerts.append(QStringLiteral("far_from_center"));
    }
    for (const auto& w : result.warnings) {
        const QString qs = QString::fromStdString(w);
        if (!alerts.contains(qs)) {
            alerts.append(qs);
        }
    }

    if (alerts.isEmpty()) {
        m_lblAvisos->setText(QStringLiteral("Avisos: Ninguno"));
        m_lblAvisos->setStyleSheet(QStringLiteral("color: #9E9E9E;"));
    } else {
        m_lblAvisos->setText(QStringLiteral("Avisos: %1").arg(alerts.join(QStringLiteral(" · "))));
        m_lblAvisos->setStyleSheet(QStringLiteral("color: #FFB74D; font-weight: bold;"));
    }
}

void MainWindow::applyDarkStyle()
{
    setStyleSheet(QStringLiteral(
        "QWidget { background-color: #121212; color: #E0E0E0; font-family: 'Segoe UI', Arial, sans-serif; font-size: 13px; }"
        "QGroupBox { border: 1px solid #2C2C2C; border-radius: 6px; margin-top: 14px; padding-top: 8px; font-weight: bold; color: #90CAF9; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 6px; }"
        "QComboBox { background-color: #1E1E1E; border: 1px solid #3A3A3A; border-radius: 4px; padding: 3px 8px; color: #FFFFFF; }"
        "QDoubleSpinBox, QSpinBox { background-color: #1E1E1E; border: 1px solid #3A3A3A; border-radius: 4px; padding: 3px 22px 3px 6px; color: #FFFFFF; }"
        "QDoubleSpinBox::up-button, QSpinBox::up-button { subcontrol-origin: border; subcontrol-position: top right; width: 20px; background-color: #2A2A2A; border-left: 1px solid #3A3A3A; border-bottom: 1px solid #3A3A3A; border-top-right-radius: 4px; }"
        "QDoubleSpinBox::down-button, QSpinBox::down-button { subcontrol-origin: border; subcontrol-position: bottom right; width: 20px; background-color: #2A2A2A; border-left: 1px solid #3A3A3A; border-bottom-right-radius: 4px; }"
        "QDoubleSpinBox::up-button:hover, QSpinBox::up-button:hover, QDoubleSpinBox::down-button:hover, QSpinBox::down-button:hover { background-color: #3A3A3A; }"
        "QDoubleSpinBox::up-arrow, QSpinBox::up-arrow, QDoubleSpinBox::down-arrow, QSpinBox::down-arrow { image: none; width: 0px; height: 0px; border: none; }"
        "QComboBox:disabled, QDoubleSpinBox:disabled, QSpinBox:disabled { color: #757575; border-color: #2A2A2A; }"
        "QPushButton { background-color: #1E1E1E; color: #E0E0E0; border: 1px solid #424242; border-radius: 4px; padding: 5px 10px; font-weight: bold; }"
        "QPushButton:hover { background-color: #2C2C2C; border-color: #90CAF9; }"
        "QPushButton:disabled { color: #616161; border-color: #2A2A2A; }"
        "QPushButton#btnIniciar { color: #00E676; border-color: #2E7D32; }"
        "QPushButton#btnDetener { color: #FF5252; border-color: #C62828; }"
        "QRadioButton { spacing: 6px; padding: 4px 8px; border-radius: 4px; border: 1px solid transparent; color: #B0B0B0; }"
        "QRadioButton:checked { background-color: #1B2E24; border: 1px solid #00E676; color: #FFFFFF; font-weight: bold; }"
        "QRadioButton::indicator { width: 12px; height: 12px; border-radius: 7px; border: 2px solid #757575; background-color: #181818; }"
        "QRadioButton::indicator:checked { border: 2px solid #00E676; background-color: #00E676; }"
        "QCheckBox { spacing: 6px; color: #E0E0E0; }"
        "QLabel#lblBadgeEstado { background-color: #37474F; color: #FFFFFF; border-radius: 6px; padding: 10px; font-size: 14px; font-weight: bold; }"
        "QLabel#lblFrescura { color: #00E676; font-weight: bold; }"
        "QFrame#topBar, QFrame#bottomBar { background-color: #181818; border: 1px solid #2A2A2A; border-radius: 6px; }"
    ));
}
