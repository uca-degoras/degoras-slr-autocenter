// Prueba de integración de la Parte A de la issue 22:
// FrameImageConverter + SessionOverlayGeometry + GuiSessionController (core::Session + LatestSink -> Qt).

#include "FrameImageConverter.h"
#include "GuiSessionController.h"
#include "SessionOverlayGeometry.h"

#include "check.h"
#include "degoras/calibration/calibration.hpp"
#include "degoras/core/scripted_detector.hpp"
#include "degoras/mount_signal/mount_signal.hpp"
#include "frame_source/frame_source.hpp"

#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

#include <chrono>
#include <memory>
#include <vector>

namespace
{

std::shared_ptr<frame_source::Frame> makeSyntheticFrame(
    std::uint64_t index,
    int width,
    int height,
    std::uint16_t fillValue,
    const std::shared_ptr<const frame_source::SeriesInfo>& series)
{
    auto f = std::make_shared<frame_source::Frame>();
    f->index = index;
    f->image.width = width;
    f->image.height = height;
    f->image.bitDepth = 16;
    f->image.px.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), fillValue);
    f->bits_per_sample = 16;
    f->white_level = 65535;
    f->pixel_format = series ? series->sensor_pattern : frame_source::PixelFormat::Mono;
    f->series = series;
    return f;
}

void testFrameImageConverter()
{
    // Puntero nulo y fotograma vacío -> QImage nulo sin lanzar.
    CHECK(degoras::gui::frameToQImage(nullptr).isNull());

    frame_source::Frame emptyFrame;
    CHECK(degoras::gui::frameToQImage(&emptyFrame).isNull());

    // Conversión lineal 16 -> 8 bits.
    auto series = std::make_shared<frame_source::SeriesInfo>();
    auto f = makeSyntheticFrame(0, 4, 3, 0x8000, series);
    f->image.px[0] = 0x0000;
    f->image.px[1] = 0xFFFF;

    const QImage linear = degoras::gui::frameToQImage(f.get(), false);
    CHECK(!linear.isNull());
    CHECK(linear.width() == 4);
    CHECK(linear.height() == 3);
    CHECK(linear.format() == QImage::Format_Grayscale8);
    CHECK(linear.scanLine(0)[0] == 0);
    CHECK(linear.scanLine(0)[1] == 255);
    CHECK(linear.scanLine(0)[2] == 128);

    // Auto-stretch sobre rango estrecho [100, 300].
    auto dim = makeSyntheticFrame(1, 2, 2, 200, series);
    dim->image.px[0] = 100;
    dim->image.px[3] = 300;
    const QImage stretched = degoras::gui::frameToQImage(dim.get(), true);
    CHECK(!stretched.isNull());
    CHECK(stretched.scanLine(0)[0] == 0);
    CHECK(stretched.scanLine(1)[1] == 255);
}

void testSessionOverlayGeometry()
{
    const auto loaded = degoras::calibration::CalibrationSet::load_file(CALIBRATION_JSON_PATH);
    CHECK(loaded.set.has_value());
    const auto& calSet = *loaded.set;

    // Cámara SFEL (ASI585MC): tiene escala, giro, field_stop y C-SPAD 73"x73".
    frame_source::SeriesInfo sfel;
    sfel.camera_id = "ASI585MC";
    sfel.width = 3840;
    sfel.height = 2160;
    sfel.sensor_pattern = frame_source::PixelFormat::BayerRGGB;

    degoras::calibration::BindOptions opts;
    opts.reference = "sensor_center";

    const auto geom = degoras::gui::computeSessionOverlayGeometry(calSet, sfel, opts);
    CHECK(geom.valid);
    CHECK(geom.scale_arcsec_per_px.has_value());
    CHECK(*geom.scale_arcsec_per_px > 0.0);
    CHECK(geom.roll_deg.has_value());
    CHECK(geom.cspad.has_value());
    CHECK_NEAR(geom.cspad->width_arcsec, 73.0, 1e-6);
    CHECK_NEAR(geom.cspad->height_arcsec, 73.0, 1e-6);
    CHECK(geom.cspad->width_px > 0.0);

    // Al aplicar un offset de sesión en Az/El sobre el C-SPAD, su centro en píxeles se desplaza.
    degoras::calibration::BindOptions offsetOpts = opts;
    offsetOpts.cspad_offset_arcsec = std::make_pair(10.0, -5.0);
    const auto geomOffset = degoras::gui::computeSessionOverlayGeometry(calSet, sfel, offsetOpts);
    CHECK(geomOffset.cspad.has_value());
    CHECK(geomOffset.cspad->center_x_px != geom.cspad->center_x_px ||
          geomOffset.cspad->center_y_px != geom.cspad->center_y_px);

    // Un desajuste de flip (Mismatch) deja la geometría no válida (sin escala ni C-SPAD).
    frame_source::SeriesInfo badFlip = sfel;
    badFlip.acquisition_flip = frame_source::FlipMode::Horizontal;
    const auto geomBad = degoras::gui::computeSessionOverlayGeometry(calSet, badFlip, opts);
    CHECK(!geomBad.valid);
    CHECK(!geomBad.scale_arcsec_per_px.has_value());
    CHECK(!geomBad.cspad.has_value());
}

void testGuiSessionControllerFastRetainsLastFrame()
{
    const auto loaded = degoras::calibration::CalibrationSet::load_file(CALIBRATION_JSON_PATH);
    CHECK(loaded.set.has_value());

    auto series = std::make_shared<frame_source::SeriesInfo>();
    series->source_name = "memory_gui_test";
    series->camera_id = "ASI585MC";
    series->width = 16;
    series->height = 12;
    series->sensor_pattern = frame_source::PixelFormat::BayerRGGB;
    series->acquisition_flip = frame_source::FlipMode::None;

    std::vector<std::shared_ptr<const frame_source::Frame>> frames;
    for (std::uint64_t i = 0; i < 6; ++i) {
        frames.push_back(makeSyntheticFrame(i, 16, 12, static_cast<std::uint16_t>(1000 * (i + 1)), series));
    }

    auto detector = std::make_unique<degoras::core::ScriptedDetector>();
    for (std::uint64_t i = 0; i < 4; ++i) {
        detector->set_at(i, 8.0 + static_cast<double>(i) * 0.1, 6.0);
    }

    auto manualMount = degoras::mount_signal::make_manual_mount();

    degoras::core::PipelineConfig cfg;
    cfg.source = std::make_unique<frame_source::MemoryFrameSource>(std::move(frames));
    cfg.calibration = *loaded.set;
    cfg.detector = std::move(detector);
    cfg.mount = std::move(manualMount.signal);
    cfg.mode = degoras::tracking::Mode::Satellite;
    cfg.params = degoras::tracking::Params::defaults(degoras::tracking::Mode::Satellite);

    degoras::gui::GuiSessionController controller;

    int framesReceived = 0;
    int geomUpdates = 0;
    bool finishedReceived = false;
    degoras::tracking::SessionState finalState = degoras::tracking::SessionState::Running;
    QImage lastImg;
    degoras::gui::SessionOverlayGeometry lastGeom;

    QEventLoop loop;
    QObject::connect(
        &controller, &degoras::gui::GuiSessionController::frameOutputReady,
        &loop, [&](const QImage& img, const degoras::result::FrameResult&) {
            ++framesReceived;
            lastImg = img;
        });

    QObject::connect(
        &controller, &degoras::gui::GuiSessionController::overlayGeometryChanged,
        &loop, [&](const degoras::gui::SessionOverlayGeometry& geom) {
            ++geomUpdates;
            lastGeom = geom;
        });

    QObject::connect(
        &controller, &degoras::gui::GuiSessionController::sessionFinished,
        &loop, [&](degoras::tracking::SessionState st, const QString&) {
            finishedReceived = true;
            finalState = st;
            loop.quit();
        });

    QTimer::singleShot(3000, &loop, &QEventLoop::quit);

    CHECK(controller.startCustomSession(std::move(cfg), manualMount.control));
    controller.setMountTransitActive(false);
    loop.exec();

    CHECK(finishedReceived);
    CHECK(finalState == degoras::tracking::SessionState::Finished);
    CHECK(framesReceived >= 1);
    CHECK(geomUpdates >= 1);
    CHECK(lastGeom.valid);
    CHECK(lastGeom.scale_arcsec_per_px.has_value());
    CHECK(!lastImg.isNull());
    CHECK(lastImg.width() == 16);
    CHECK(lastImg.height() == 12);

    // Toggling auto-stretch con la sesión ya terminada vuelve a emitir la imagen reescalada.
    const int beforeToggle = framesReceived;
    controller.setAutoStretchImage(true);
    CHECK(framesReceived == beforeToggle + 1);

    // Cambiar referencia en caliente recalcula overlayGeometry sin fallos.
    const int geomBefore = geomUpdates;
    controller.setManualReference(100.0, 200.0);
    controller.setReference(QStringLiteral("frame_center"));
    CHECK(geomUpdates == geomBefore + 2);

    controller.stop();
    CHECK(!controller.isRunning());
}

void testGuiSessionControllerMountAndLost()
{
    const auto loaded = degoras::calibration::CalibrationSet::load_file(CALIBRATION_JSON_PATH);
    CHECK(loaded.set.has_value());

    auto series = std::make_shared<frame_source::SeriesInfo>();
    series->source_name = "memory_mount_lost";
    series->camera_id = "ASI585MC";
    series->width = 8;
    series->height = 8;
    series->sensor_pattern = frame_source::PixelFormat::BayerRGGB;
    series->acquisition_flip = frame_source::FlipMode::None;
    series->frame_period = std::chrono::milliseconds(25);

    std::vector<std::shared_ptr<const frame_source::Frame>> frames;
    for (std::uint64_t i = 0; i < 14; ++i) {
        frames.push_back(makeSyntheticFrame(i, 8, 8, 2000, series));
    }

    auto detector = std::make_unique<degoras::core::ScriptedDetector>();
    // Primeros 6 fotogramas con detección (entra en Tracking), resto sin detección (pasa a Lost).
    for (std::uint64_t i = 0; i < 6; ++i) {
        detector->set_at(i, 4.0, 4.0);
    }

    auto manualMount = degoras::mount_signal::make_manual_mount();

    auto memSource = std::make_unique<frame_source::MemoryFrameSource>(std::move(frames));
    auto paced = std::make_unique<frame_source::PacedSource>(
        std::move(memSource), frame_source::PaceMode::Realtime, 1.0);

    degoras::core::PipelineConfig cfg;
    cfg.source = std::move(paced);
    cfg.calibration = *loaded.set;
    cfg.detector = std::move(detector);
    cfg.mount = std::move(manualMount.signal);
    cfg.mode = degoras::tracking::Mode::Satellite;
    cfg.params = degoras::tracking::Params::defaults(degoras::tracking::Mode::Satellite);
    cfg.params.confirm_frames = 2;
    cfg.params.lose_frames = 3;
    cfg.params.post_signal_holdoff_frames = 1;
    cfg.params.settle_frames = 1;
    cfg.params.unstable_timeout_frames = 4;

    degoras::gui::GuiSessionController controller;

    bool sawTracking = false;
    bool sawUnstableMount = false;
    bool sawLostWithHeldVector = false;
    bool finished = false;

    QEventLoop loop;
    QObject::connect(
        &controller, &degoras::gui::GuiSessionController::frameOutputReady,
        &loop, [&](const QImage&, const degoras::result::FrameResult& res) {
            if (res.track_state == degoras::tracking::TrackState::Tracking) {
                sawTracking = true;
                // Activa la señal de montura en tránsito mientras sigue al objetivo.
                controller.setMountTransitActive(true);
            }
            if (res.track_state == degoras::tracking::TrackState::Unstable &&
                res.mount_signal == degoras::tracking::MountSignalStatus::Active) {
                sawUnstableMount = true;
                // Desactiva para permitir que la ausencia de blanco lleve a Lost.
                controller.setMountTransitActive(false);
            }
            if (res.track_state == degoras::tracking::TrackState::Lost &&
                res.vector.has_value() &&
                res.vector->freshness == degoras::tracking::Freshness::Held) {
                sawLostWithHeldVector = true;
            }
        });

    QObject::connect(
        &controller, &degoras::gui::GuiSessionController::sessionFinished,
        &loop, [&](degoras::tracking::SessionState, const QString&) {
            finished = true;
            loop.quit();
        });

    QTimer::singleShot(4000, &loop, &QEventLoop::quit);

    CHECK(controller.startCustomSession(std::move(cfg), manualMount.control));
    loop.exec();

    CHECK(finished);
    CHECK(sawTracking);
    CHECK(sawUnstableMount);
    CHECK(sawLostWithHeldVector);

    controller.stop();
}

void testRealPngSequenceIfPresent()
{
    const std::filesystem::path rasaDir = "images/RASA-8_ASI2600MMPRO/ALTAIR/2026-10-28_19_18_05Z";
    if (!std::filesystem::exists(rasaDir)) {
        return;
    }

    degoras::gui::GuiSessionConfig cfg;
    cfg.png_directory = rasaDir;
    cfg.calibration_json_path = CALIBRATION_JSON_PATH;
    cfg.pace_mode = frame_source::PaceMode::Realtime;
    cfg.frame_period = std::chrono::milliseconds(285);
    cfg.mode = degoras::tracking::Mode::Stars;

    degoras::gui::GuiSessionController controller;
    int framesReceived = 0;
    QImage lastImg;
    degoras::result::FrameResult lastRes;
    QEventLoop loop;

    QObject::connect(
        &controller, &degoras::gui::GuiSessionController::frameOutputReady,
        &loop, [&](const QImage& img, const degoras::result::FrameResult& res) {
            ++framesReceived;
            lastImg = img;
            lastRes = res;
            if (framesReceived >= 2) {
                loop.quit();
            }
        });

    QObject::connect(
        &controller, &degoras::gui::GuiSessionController::sessionFinished,
        &loop, [&](degoras::tracking::SessionState, const QString&) {
            loop.quit();
        });

    QTimer::singleShot(10000, &loop, &QEventLoop::quit);

    CHECK(controller.startPngSession(cfg));
    loop.exec();
    controller.stop();

    CHECK(framesReceived >= 1);
    CHECK(!lastImg.isNull());
    CHECK(lastImg.width() <= 1600);
    CHECK(controller.latestSourceFrameSize().width() == 6248);
    CHECK(controller.latestSourceFrameSize().height() == 4176);
    CHECK(lastRes.camera_id == "ASI2600MM");
}

} // namespace

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);

    testFrameImageConverter();
    testSessionOverlayGeometry();
    testGuiSessionControllerFastRetainsLastFrame();
    testGuiSessionControllerMountAndLost();
    testRealPngSequenceIfPresent();

    return 0;
}
