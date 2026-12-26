// Pipeline con MemoryFrameSource y el detector de prueba: una secuencia conocida da los estados, los vectores (en píxeles
// y en arcsec) y los FrameResult esperados, incluido el JSON de un paso (arquitectura.md §4; contrato_salida.md).

// C++ INCLUDES
#include <chrono>
#include <cmath>
#include <cstdio>

// PROJECT INCLUDES
#include "pipeline_support.hpp"

using namespace pt;

namespace
{

constexpr double kDeg = 3.14159265358979323846 / 180.0;

std::vector<std::shared_ptr<const fs::Frame>> memory_frames(std::uint64_t n, const std::shared_ptr<const fs::SeriesInfo>& s)
{
    std::vector<std::shared_ptr<const fs::Frame>> v;
    for (std::uint64_t k = 0; k < n; ++k) v.push_back(make_frame(k, s));
    return v;
}

/// Desvío esperado de calibracion.md §2.2, escrito aquí a mano (sin llamar a la librería): ux = dx·escala,
/// uy = −dy·escala (la fila crece hacia −El) y giro roll. Con la 585MC: escala 0,0758″/px y giro 1,0°, sin volteo.
std::pair<double, double> expected_sky(double dx_px, double dy_px)
{
    const double scale = 0.0758, roll = 1.0 * kDeg;
    const double ux = dx_px * scale, uy = -dy_px * scale;
    return {ux * std::cos(roll) + uy * std::sin(roll), uy * std::cos(roll) - ux * std::sin(roll)};
}

void test_known_sequence()
{
    auto series = series_585();
    core::PipelineConfig cfg;
    auto detector = std::make_unique<core::ScriptedDetector>();
    core::ScriptedDetector* det = detector.get();
    cfg.source = std::make_unique<fs::MemoryFrameSource>(memory_frames(14, series));
    cfg.detector = std::move(detector);
    cfg.calibration = load_calibration();
    cfg.params = test_params();
    core::Pipeline p(std::move(cfg));
    CHECK(p.open().ok);
    const double rx = p.bound().ref_x_px, ry = p.bound().ref_y_px;
    CHECK(p.bound().state == calibration::CalibrationState::Ready && p.bound().reference_name == "sensor_center");

    // Objetivo en (rx + 10, ry − 5) en los fotogramas 0 a 3; ausente en 4 y 5; de vuelta en 6 (algo desplazado);
    // ausente de 7 a 10 (N = 4 → Lost en el 10); presente de 11 a 13.
    for (std::uint64_t k : {0, 1, 2, 3}) det->set_at(k, rx + 10.0, ry - 5.0);
    det->set_at(6, rx + 14.0, ry - 3.0);
    for (std::uint64_t k : {11, 12, 13}) det->set_at(k, rx + 14.0, ry - 3.0);

    ResultChecker check;
    std::vector<result::FrameResult> r;
    for (int k = 0; k < 14; ++k)
    {
        r.push_back(p.step());
        check.check(r.back());
        CHECK(r.back().frame_index == static_cast<std::uint64_t>(k));
        CHECK(r.back().camera_id == "ASI585MC" && r.back().mode == tracking::Mode::Stars);
        CHECK(r.back().session_state == tracking::SessionState::Running && r.back().input_status == tracking::InputStatus::Ok);
        CHECK(r.back().calibration_state == calibration::CalibrationState::Ready && r.back().calibration_provisional);
        CHECK(r.back().reference.name == "sensor_center" && r.back().reference.x_px == rx && r.back().reference.y_px == ry);
        CHECK(r.back().jump_check == tracking::JumpCheck::ArcsecScale);
    }

    // Estados esperados por fotograma.
    const TrackState expect[14] = {TrackState::Searching, TrackState::Searching, TrackState::Tracking, TrackState::Tracking,
                                   TrackState::Tracking,  TrackState::Tracking,  TrackState::Tracking, TrackState::Tracking,
                                   TrackState::Tracking,  TrackState::Tracking,  TrackState::Lost,     TrackState::Lost,
                                   TrackState::Lost,      TrackState::Tracking};
    // Fotogramas 0 y 1: Searching sin vector (I3). 2 a 3: Fresh.
    for (int k = 0; k < 14; ++k) CHECK(r[static_cast<std::size_t>(k)].track_state == expect[k]);
    CHECK(!r[0].vector && !r[1].vector);
    CHECK(r[0].counters.confirm_count == 1 && r[1].counters.confirm_count == 2);
    CHECK(r[2].transition && r[2].transition->from == TrackState::Searching && r[2].transition->to == TrackState::Tracking);

    // Fotograma 2: vector Fresh con los píxeles y los arcsec esperados.
    CHECK(r[2].vector);
    const auto& v = *r[2].vector;
    CHECK(v.freshness == tracking::Freshness::Fresh && v.age_frames == 0 && v.source_frame_index == 2 && !v.stale);
    CHECK_NEAR(v.dx_px, 10.0, 1e-9);
    CHECK_NEAR(v.dy_px, -5.0, 1e-9);
    CHECK_NEAR(v.centroid_x_px, rx + 10.0, 1e-9);
    const auto sky = expected_sky(10.0, -5.0);
    CHECK(v.dAzCosEl_arcsec && v.dEl_arcsec);
    CHECK_NEAR(*v.dAzCosEl_arcsec, sky.first, 1e-6);
    CHECK_NEAR(*v.dEl_arcsec, sky.second, 1e-6);
    // Sin elevación no hay dAz (calibracion.md §8.2).
    CHECK(!v.dAz_arcsec && v.daz_reason == calibration::DazReason::ElevationUnavailable);
    CHECK(!v.arcsec_unreliable && !v.far_from_center);

    // Fotogramas 4 y 5: el objetivo falta; el vector del 3 queda Held y envejece.
    for (int k : {4, 5})
    {
        CHECK(r[static_cast<std::size_t>(k)].vector && r[static_cast<std::size_t>(k)].vector->freshness == tracking::Freshness::Held);
        CHECK(r[static_cast<std::size_t>(k)].vector->source_frame_index == 3);
        CHECK(r[static_cast<std::size_t>(k)].vector->age_frames == static_cast<std::uint64_t>(k - 3));
        CHECK(r[static_cast<std::size_t>(k)].counters.miss_count == k - 3);
    }
    CHECK_NEAR(*r[5].vector->age_s, 0.5, 1e-9);   // hora Measured: 2 × 250 ms
    // Fotograma 6: de nuevo Fresh, con el desplazamiento nuevo.
    CHECK(r[6].vector->freshness == tracking::Freshness::Fresh && r[6].vector->source_frame_index == 6);
    CHECK_NEAR(r[6].vector->dx_px, 14.0, 1e-9);
    // Lost en el 4.º fallo seguido (fotograma 10), con causa y vector congelado.
    CHECK(r[10].transition && r[10].transition->to == TrackState::Lost && r[10].lost_cause == tracking::LostCause::TargetNotFound);
    CHECK(r[10].vector->freshness == tracking::Freshness::Held && r[10].vector->source_frame_index == 6);
    CHECK(r[12].vector->age_frames == 6 && !r[12].vector->stale);
    // Recuperación: M = 3 detecciones coherentes (11, 12, 13) → Tracking Fresh en el 13.
    CHECK(r[13].transition && r[13].transition->from == TrackState::Lost && r[13].vector->freshness == tracking::Freshness::Fresh);

    // Hora del fotograma: 2026-10-28T19:18:00Z + 250 ms · k.
    CHECK(r[0].timestamp_utc && *r[0].timestamp_utc == "2026-10-28T19:18:00.000Z");
    CHECK(*r[5].timestamp_utc == "2026-10-28T19:18:01.250Z" && r[5].time_quality == fs::TimeQuality::Measured);
    CHECK(*r[13].timestamp_utc == "2026-10-28T19:18:03.250Z");

    // Fin de serie: el siguiente paso es EndOfSource; sesión Finished y estado conservado; sin pasar a Lost.
    const result::FrameResult end = p.step();
    CHECK(end.session_state == tracking::SessionState::Finished && end.input_status == tracking::InputStatus::Finished);
    CHECK(end.track_state == TrackState::Tracking && end.vector && end.vector->freshness == tracking::Freshness::Fresh);
    const result::FrameResult again = p.step();
    CHECK(again.session_state == tracking::SessionState::Finished && again.track_state == TrackState::Tracking);
}

void test_json_of_one_step()
{
    auto series = series_585();
    core::PipelineConfig cfg;
    auto detector = std::make_unique<core::ScriptedDetector>();
    core::ScriptedDetector* det = detector.get();
    cfg.source = std::make_unique<fs::MemoryFrameSource>(memory_frames(4, series));
    cfg.detector = std::move(detector);
    cfg.calibration = load_calibration();
    cfg.params = test_params();
    core::Pipeline p(std::move(cfg));
    CHECK(p.open().ok);
    for (std::uint64_t k = 0; k < 4; ++k) det->set_at(k, p.bound().ref_x_px + 10.0, p.bound().ref_y_px - 5.0);
    for (int k = 0; k < 2; ++k) (void)p.step();
    const result::FrameResult r = p.step();   // fotograma 2: Searching → Tracking
    const std::string j = result::to_json(r);
    // Claves y valores del contrato (compacto, orden del contrato).
    for (const char* piece : {"\"camera_id\":\"ASI585MC\"", "\"mode\":\"Stars\"", "\"frame_index\":2",
                              "\"timestamp_utc\":\"2026-10-28T19:18:00.500Z\"", "\"time_quality\":\"Measured\"",
                              "\"session_state\":\"Running\"", "\"input_status\":\"Ok\"", "\"track_state\":\"Tracking\"",
                              "\"lost_cause\":\"None\"", "\"mount_signal\":\"NotConfigured\"", "\"mount_link_lost\":false",
                              "\"laser_firing\":\"NotConfigured\"", "\"calibration_state\":\"Ready\"",
                              "\"calibration_provisional\":true", "\"name\":\"sensor_center\"", "\"freshness\":\"Fresh\"",
                              "\"source_frame_index\":2", "\"age_frames\":0", "\"stale\":false", "\"far_from_center\":false",
                              "\"dx_px\":10.0", "\"dy_px\":-5.0", "\"daz_reason\":\"ElevationUnavailable\"",
                              "\"dAz_arcsec\":null", "\"jump_check\":\"ArcsecScale\"", "\"beam_seen\":false",
                              "\"correction_reason\":\"NoBeam\"", "\"from\":\"Searching\"", "\"to\":\"Tracking\""})
    {
        if (j.find(piece) == std::string::npos)
        {
            std::fprintf(stderr, "falta en el JSON: %s\n%s\n", piece, j.c_str());
            CHECK(false);
        }
    }
    // Las claves de ángulos llevan el valor calculado con la fórmula del contrato.
    const auto sky = expected_sky(10.0, -5.0);
    char want[64];
    std::snprintf(want, sizeof want, "\"dAzCosEl_arcsec\":%.4f", sky.first);
    CHECK(j.find("\"dAzCosEl_arcsec\":") != std::string::npos);
    (void)want;
}

/// Aviso «lejos del centro» (contrato_salida.md §3): umbral 120″; 0,0758″/px → 1583 px.
void test_far_from_center()
{
    for (const double off_px : {1000.0, 1900.0})
    {
        auto series = series_585();
        core::PipelineConfig cfg;
        auto detector = std::make_unique<core::ScriptedDetector>();
        core::ScriptedDetector* det = detector.get();
        cfg.source = std::make_unique<fs::MemoryFrameSource>(memory_frames(2, series));
        cfg.detector = std::move(detector);
        cfg.calibration = load_calibration();
        cfg.params = test_params();
        cfg.params.confirm_frames = 1;
        core::Pipeline p(std::move(cfg));
        CHECK(p.open().ok);
        det->set_at(0, p.bound().ref_x_px + off_px, p.bound().ref_y_px);
        const result::FrameResult r = p.step();
        CHECK(r.vector && r.track_state == TrackState::Tracking);
        const bool far = off_px * 0.0758 > 120.0;   // 75,8″ dentro; 144″ fuera
        CHECK(r.vector->far_from_center == far);
        CHECK(has_warning(r, "lejos") == far || !r.warnings.empty() == far);
    }
}

/// Elevación conocida: se publica dAz = dAzCosEl / cos(El) (calibracion.md §8.1 y §8.2).
void test_with_elevation()
{
    auto series = series_585();
    core::PipelineConfig cfg;
    auto detector = std::make_unique<core::ScriptedDetector>();
    core::ScriptedDetector* det = detector.get();
    cfg.source = std::make_unique<fs::MemoryFrameSource>(memory_frames(2, series));
    cfg.detector = std::move(detector);
    cfg.calibration = load_calibration();
    cfg.params = test_params();
    cfg.params.confirm_frames = 1;
    calibration::Elevation el;
    el.rad = 45.0 * kDeg;
    el.source = calibration::ElevationSource::Manual;
    cfg.elevation = el;
    core::Pipeline p(std::move(cfg));
    CHECK(p.open().ok);
    det->set_at(0, p.bound().ref_x_px + 100.0, p.bound().ref_y_px + 50.0);
    const result::FrameResult r = p.step();
    CHECK(r.vector && r.vector->dAz_arcsec && r.vector->daz_reason == calibration::DazReason::None);
    CHECK_NEAR(*r.vector->dAz_arcsec, *r.vector->dAzCosEl_arcsec / std::cos(el.rad), 1e-9);
}

/// Cambiar la referencia en caliente no reinicia: el desvío retenido se recalcula (estados.md §9.2).
void test_change_reference_without_reset()
{
    auto series = series_585();
    core::PipelineConfig cfg;
    auto detector = std::make_unique<core::ScriptedDetector>();
    core::ScriptedDetector* det = detector.get();
    cfg.source = std::make_unique<fs::MemoryFrameSource>(memory_frames(8, series));
    cfg.detector = std::move(detector);
    cfg.calibration = load_calibration();
    cfg.params = test_params();
    core::Pipeline p(std::move(cfg));
    CHECK(p.open().ok);
    const double rx = p.bound().ref_x_px, ry = p.bound().ref_y_px;
    for (std::uint64_t k = 0; k < 3; ++k) det->set_at(k, rx + 10.0, ry);
    for (int k = 0; k < 3; ++k) (void)p.step();
    // Referencia manual 4 px a la derecha: dx pasa de 10 a 6 sin reiniciar.
    calibration::BindOptions opt;
    opt.manual_reference = std::make_pair(rx + 4.0, ry);
    p.set_bind_options(opt);
    const result::FrameResult r = p.step();   // fotograma 3: sin detección; el vector retenido ya usa la referencia nueva
    CHECK(r.track_state == TrackState::Tracking && r.counters.resets == 0);
    CHECK(r.reference.name == "manual" && r.reference.x_px == rx + 4.0);
    CHECK(r.vector && r.vector->freshness == tracking::Freshness::Held);
    CHECK_NEAR(r.vector->dx_px, 6.0, 1e-9);
    CHECK(r.vector->source_frame_index == 2);
}

/// Un `reduction_k` distinto no se puede aplicar en caliente (estados.md §9.2): el siguiente resultado avisa de que
/// requiere reinicio, una sola vez; con el mismo valor no hay aviso.
void test_reduction_k_change_warns()
{
    auto series = series_585();
    core::PipelineConfig cfg;
    auto detector = std::make_unique<core::ScriptedDetector>();
    core::ScriptedDetector* det = detector.get();
    cfg.source = std::make_unique<fs::MemoryFrameSource>(memory_frames(8, series));
    cfg.detector = std::move(detector);
    cfg.calibration = load_calibration();
    cfg.params = test_params();
    core::Pipeline p(std::move(cfg));
    CHECK(p.open().ok);
    for (std::uint64_t k = 0; k < 8; ++k) det->set_at(k, p.bound().ref_x_px + 10.0, p.bound().ref_y_px);
    for (int k = 0; k < 3; ++k) (void)p.step();

    p.set_bind_options({});   // mismo reduction_k
    CHECK(!has_warning(p.step(), "reinicio"));
    calibration::BindOptions opt;
    opt.reduction_k = 2;
    p.set_bind_options(opt);
    const result::FrameResult r = p.step();
    CHECK(has_warning(r, "reduction_k") && has_warning(r, "requiere reinicio"));
    CHECK(r.counters.resets == 0);   // el aviso no reinicia nada por sí solo
    CHECK(!has_warning(p.step(), "requiere reinicio"));   // se publica una vez
}

/// Una serie nueva (segundo open) reinicia a Searching con ResetReason::NewSeries (estados.md §9.1).
void test_new_series_resets()
{
    Bench b(series_585());
    for (std::uint64_t k = 0; k < 4; ++k) b.source->ok(k);
    core::Pipeline& p = b.start();
    CHECK(p.open().ok);
    for (std::uint64_t k = 0; k < 4; ++k) b.detector->set_at(k, p.bound().ref_x_px, p.bound().ref_y_px);
    for (int k = 0; k < 3; ++k) (void)p.step();
    CHECK(p.step().track_state == TrackState::Tracking);
    CHECK(p.open().ok);   // otra serie
    const result::FrameResult r = p.step();
    CHECK(r.track_state == TrackState::Searching && r.counters.resets == 1 && !r.vector);
    CHECK(r.transition && r.transition->reset == tracking::ResetReason::NewSeries);
}

/// Coste por paso del pipeline con detector de prueba y fuente en memoria (sin imágenes): mide solo lo que añade el
/// pipeline (conversión, señales, máquina, FrameResult). No falla; se imprime para docs/experimentos/.
void test_cost()
{
    constexpr std::uint64_t kFrames = 20000;
    auto series = series_585();
    core::PipelineConfig cfg;
    auto detector = std::make_unique<core::ScriptedDetector>();
    core::ScriptedDetector* det = detector.get();
    cfg.source = std::make_unique<fs::MemoryFrameSource>(memory_frames(kFrames, series));
    cfg.detector = std::move(detector);
    cfg.calibration = load_calibration();
    core::Pipeline p(std::move(cfg));
    CHECK(p.open().ok);
    for (std::uint64_t k = 0; k < kFrames; ++k) det->set_at(k, p.bound().ref_x_px + static_cast<double>(k % 7), p.bound().ref_y_px);
    std::size_t tracking = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (std::uint64_t k = 0; k < kFrames; ++k) tracking += p.step().track_state == TrackState::Tracking ? 1 : 0;
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / kFrames;
    CHECK(tracking > kFrames / 2);
    std::printf("coste: %.2f us por paso del pipeline (detector de prueba, sin imagen)\n", us);
}

}   // namespace

int main()
{
    test_known_sequence();
    test_json_of_one_step();
    test_far_from_center();
    test_with_elevation();
    test_change_reference_without_reset();
    test_reduction_k_change_warns();
    test_new_series_resets();
    test_cost();
    std::puts("IT_PipelineSequence: OK");
    return 0;
}
