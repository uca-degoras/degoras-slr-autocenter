// Modo satélite de punta a punta (issue #44): imágenes sintéticas, SatelliteDetector, Pipeline y TrackingMachine con
// los parámetros del modo (M = 5, N = 10; estados.md §4.5). Las escenas son las de tests/data/satelite, con el
// satélite y las estrellas de cada fotograma puestos aquí. Con ellas el prototipo da candidata desde el fotograma 2,
// el primero con la ventana de 3 llena.

// C++ INCLUDES
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// PROJECT INCLUDES
#include "degoras/core/satellite_detector.hpp"
#include "pipeline_support.hpp"
#include "satellite_scene.hpp"

using namespace pt;
using satellite_test::json;

namespace
{

using Frames = std::vector<std::shared_ptr<const fs::Frame>>;
using Position = std::function<std::optional<cv::Point2d>(int)>;

json scene_of(const std::string& file, const std::string& name)
{
    const json ref = satellite_test::load_json("tests/data/satelite/" + file);
    for (const json& s : ref["series"])
        if (s["nombre"] == name)
            return s["comun"];
    std::exit(1);
}

/// 585MC sin estrellas ni haz, con el satélite donde diga `position`.
Frames frames_585(int n, const Position& position)
{
    json scene = scene_of("detector_585.json", "sin_haz");
    Frames out;
    std::shared_ptr<fs::SeriesInfo> info;
    for (int i = 0; i < n; ++i)
    {
        scene["semilla"] = 700 + i;
        scene["fuentes"] = json::array();
        if (const auto p = position(i))
            scene["fuentes"].push_back({p->x, p->y, 60.0, 15.0, 15.0});
        const cv::Mat img = satellite_test::draw_scene(scene);
        if (!info)
            info = satellite_test::image_series("ASI585MC", img.size(), fs::PixelFormat::BayerRGGB);
        out.push_back(satellite_test::image_frame(img, static_cast<std::uint64_t>(i), info));
    }
    return out;
}

cv::Point2d satellite_585(int i) { return {600.3 + 2.0 * i, 470.6 - i}; }

/// Satélite que falta en los fotogramas 10 a 21.
std::optional<cv::Point2d> satellite_with_gap(int i)
{
    return i >= 10 && i < 22 ? std::nullopt : std::optional<cv::Point2d>(satellite_585(i));
}

std::unique_ptr<core::Pipeline> make_pipeline(const Frames& frames, core::SatelliteConfig config = {},
                                              std::unique_ptr<core::BeamDetector> beam = nullptr)
{
    core::PipelineConfig c;
    c.source = std::make_unique<fs::MemoryFrameSource>(frames);
    c.calibration = load_calibration();
    c.detector = std::make_unique<core::SatelliteDetector>(std::move(config));
    c.beam_detector = std::move(beam);
    c.mode = tracking::Mode::Satellite;
    c.params = tracking::Params::defaults(tracking::Mode::Satellite);
    CHECK(c.params.confirm_frames == 5 && c.params.lose_frames == 10);
    return std::make_unique<core::Pipeline>(std::move(c));
}

std::vector<result::FrameResult> run(core::Pipeline& pipeline, std::size_t n)
{
    std::vector<result::FrameResult> out;
    ResultChecker checker;
    for (std::size_t i = 0; i < n; ++i)
    {
        out.push_back(pipeline.step());
        checker.check(out.back());
        CHECK(out.back().input_status == tracking::InputStatus::Ok);
        CHECK(out.back().calibration_state != calibration::CalibrationState::Missing);
    }
    return out;
}

bool fresh(const result::FrameResult& r) { return r.vector && r.vector->freshness == tracking::Freshness::Fresh; }

void check_state(const result::FrameResult& r, TrackState state)
{
    if (r.track_state != state)
        std::fprintf(stderr, "fotograma %llu: estado %d, se esperaba %d\n",
                     static_cast<unsigned long long>(r.frame_index), static_cast<int>(r.track_state),
                     static_cast<int>(state));
    CHECK(r.track_state == state);
}

/// Confirma con 5, pierde con 10 y se recupera con 5 (estados.md §4.1, §4.2 y §4.4).
void test_confirm_lose_recover()
{
    const Frames frames = frames_585(30, satellite_with_gap);
    const auto r = run(*make_pipeline(frames), frames.size());
    for (int i = 0; i < 6; ++i)                     // candidatas en 2, 3, 4 y 5: todavía no
    {
        check_state(r[i], TrackState::Searching);
        CHECK(!r[i].vector && r[i].counters.confirm_count == std::max(0, i - 1));
    }
    for (int i = 6; i < 10; ++i)
    {
        check_state(r[i], TrackState::Tracking);
        CHECK(fresh(r[i]) && !(r[i].target_metrics && r[i].target_metrics->saturated));
        const cv::Point2d p = satellite_585(i);
        CHECK(std::hypot(r[i].vector->centroid_x_px - p.x, r[i].vector->centroid_y_px - p.y) < 0.5);
    }
    // Desaparece en el 10. La mediana lo ve un fotograma más, pero el fotograma actual no: no es candidata.
    for (int i = 10; i < 19; ++i)
    {
        check_state(r[i], TrackState::Tracking);
        CHECK(!fresh(r[i]) && r[i].vector->source_frame_index == 9 && r[i].counters.miss_count == i - 9);
    }
    for (int i = 19; i < 27; ++i)                   // décimo fallo en el 19; vuelve en el 22 y se ve en el 23
    {
        check_state(r[i], TrackState::Lost);
        CHECK(r[i].lost_cause == tracking::LostCause::TargetNotFound);
        CHECK(!fresh(r[i]) && r[i].vector->source_frame_index == 9);    // último valor conservado, sin caducar
        CHECK(r[i].counters.confirm_count == std::max(0, i - 22));
    }
    for (int i = 27; i < 30; ++i)
    {
        check_state(r[i], TrackState::Tracking);
        CHECK(fresh(r[i]));
        const cv::Point2d p = satellite_585(i);
        CHECK(std::hypot(r[i].vector->centroid_x_px - p.x, r[i].vector->centroid_y_px - p.y) < 0.5);
    }
}

/// Sin satélite no confirma nada, tampoco con el haz en la imagen.
void test_no_satellite()
{
    json scene = scene_of("detector_585.json", "sin_satelite");
    Frames frames;
    std::shared_ptr<fs::SeriesInfo> info;
    for (int i = 0; i < 12; ++i)
    {
        scene["semilla"] = 900 + i;
        const cv::Mat img = satellite_test::draw_scene(scene);
        if (!info)
            info = satellite_test::image_series("ASI585MC", img.size(), fs::PixelFormat::BayerRGGB);
        frames.push_back(satellite_test::image_frame(img, static_cast<std::uint64_t>(i), info));
    }
    for (const result::FrameResult& r : run(*make_pipeline(frames), frames.size()))
    {
        check_state(r, TrackState::Searching);
        CHECK(!r.vector);
    }
}

/// Serie nueva: la máquina y el detector empiezan de cero. Si el detector conservara su ventana, daría candidata ya en
/// el primer fotograma y se confirmaría en el 4, no en el 6.
void test_new_series()
{
    const Frames frames = frames_585(8, [](int i) { return std::optional<cv::Point2d>(satellite_585(i)); });
    const auto pipeline = make_pipeline(frames);
    for (int pass = 0; pass < 2; ++pass)
    {
        CHECK(pipeline->open().ok);
        const auto r = run(*pipeline, frames.size());
        for (int i = 0; i < 8; ++i)
            check_state(r[i], i < 6 ? TrackState::Searching : TrackState::Tracking);
        CHECK(!r[5].vector && fresh(r[6]));
        if (pass == 1)
            CHECK(r[0].transition && r[0].transition->reset == tracking::ResetReason::NewSeries);
    }
}

/// Maniobra de la montura vista en la imagen: en el fotograma 9 el campo de estrellas da un salto.
///
/// El detector avisa con global_change y deja de dar candidata hasta volver a llenar su ventana (del 9 al 11).
/// La máquina IGNORA global_change sin candidata: aplica la fila 3 de estados.md §8 y cuenta un fallo, así que no
/// pasa a Unstable. Es el comportamiento decidido hoy, a la espera de lo que diga Juan; si cambia la fila 3, cambia
/// este test.
void test_manoeuvre()
{
    json scene = scene_of("detector_rasa.json", "maniobra");
    Frames frames;
    std::shared_ptr<fs::SeriesInfo> info;
    for (int i = 0; i < 16; ++i)
    {
        const double jump = i >= 9 ? 1.0 : 0.0;
        scene["semilla"] = 800 + i;
        scene["campo"] = {60.0 * i + 90.0 * jump, -22.0 * i + 70.0 * jump};
        scene["fuentes"] = {{462.3 + 0.4 * i, 337.6 - 0.2 * i, 90.0, 0.8, 0.8}};
        const cv::Mat img = satellite_test::draw_scene(scene);
        if (!info)
            info = satellite_test::image_series("ASI2600MM", img.size(), fs::PixelFormat::Mono);
        frames.push_back(satellite_test::image_frame(img, static_cast<std::uint64_t>(i), info));
    }
    core::SatelliteConfig config;
    config.rasa.search_x_px = 450.0;
    config.rasa.search_y_px = 350.0;
    config.rasa.roi_half_side = 250;

    // El detector solo: avisa en el 9 y únicamente ahí. Sin esto, los fallos de abajo podrían ser por otra causa.
    core::SatelliteDetector detector(config);
    for (const auto& f : frames)
    {
        const core::DetectionOutcome o = detector.detect(*f, core::ModeContext{tracking::Mode::Satellite});
        CHECK(o.found == (f->index >= 2 && (f->index < 9 || f->index > 11)));
        CHECK(o.global_change == (f->index == 9));
    }

    const auto r = run(*make_pipeline(frames, config), frames.size());
    for (int i = 0; i < 16; ++i)
    {
        check_state(r[i], i < 6 ? TrackState::Searching : TrackState::Tracking);
        CHECK(r[i].unstable_causes_mask == 0);
        CHECK(r[i].counters.miss_count == (i >= 9 && i <= 11 ? i - 8 : 0));
        if (i >= 6)
            CHECK(fresh(r[i]) == (i < 9 || i > 11));
    }

    // Con report_manoeuvre a falso no avisa.
    config.rasa.report_manoeuvre = false;
    core::SatelliteDetector silent(config);
    for (const auto& f : frames)
        CHECK(!silent.detect(*f, core::ModeContext{tracking::Mode::Satellite}).global_change);
}

/// El haz es secundario (estados.md §7.5 y §10): verlo, no verlo o que su detector falle no cambia nada del objetivo.
void test_secondary_beam()
{
    const Frames frames = frames_585(30, satellite_with_gap);
    const auto alone = run(*make_pipeline(frames), frames.size());
    check_state(alone[6], TrackState::Tracking);    // la serie recorre Searching, Tracking y Lost
    check_state(alone[19], TrackState::Lost);

    auto beam = std::make_unique<core::ScriptedBeamDetector>();
    const auto seen = [](int i) { return i % 3 == 0; };
    for (int i = 0; i < 30; ++i)
    {
        if (seen(i))
            beam->set_at(static_cast<std::uint64_t>(i), 640.0 + i, 500.0);
        else if (i % 3 == 1)
            beam->set_throw(static_cast<std::uint64_t>(i));
    }
    const auto both = run(*make_pipeline(frames, {}, std::move(beam)), frames.size());
    for (int i = 0; i < 30; ++i)
    {
        CHECK(both[i].laser_beam.beam_seen == seen(i));
        CHECK(both[i].track_state == alone[i].track_state && both[i].lost_cause == alone[i].lost_cause);
        CHECK(both[i].unstable_causes_mask == alone[i].unstable_causes_mask);
        CHECK(both[i].counters.confirm_count == alone[i].counters.confirm_count);
        CHECK(both[i].counters.miss_count == alone[i].counters.miss_count);
        CHECK(both[i].vector.has_value() == alone[i].vector.has_value() && fresh(both[i]) == fresh(alone[i]));
        if (both[i].vector)
            CHECK(both[i].vector->centroid_x_px == alone[i].vector->centroid_x_px &&
                  both[i].vector->centroid_y_px == alone[i].vector->centroid_y_px);
    }
}

}   // namespace

int main()
{
    test_no_satellite();
    test_confirm_lose_recover();
    test_new_series();
    test_manoeuvre();
    test_secondary_beam();
    std::printf("IT_PipelineSatellite: OK\n");
    return 0;
}
