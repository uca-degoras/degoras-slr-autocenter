// Calibración Missing, Mismatch, MismatchAccepted y ReferenceUnusable en el pipeline: el resultado lleva solo píxeles (o
// los arcsec marcados) y el estado correspondiente (estados.md §8 filas 14 a 17; contrato_salida.md §4).

// C++ INCLUDES
#include <cstdio>

// PROJECT INCLUDES
#include "pipeline_support.hpp"

using namespace pt;

namespace
{

/// Cuatro fotogramas con el objetivo 10 px a la derecha y 5 hacia abajo de (cx, cy); confirm_frames = 1.
struct Run
{
    std::vector<result::FrameResult> r;
    calibration::BoundCalibration bound;
};

Run run(std::shared_ptr<const fs::SeriesInfo> series, const calibration::BindOptions& opts, bool jump_threshold_px = false)
{
    Bench b(series);
    for (std::uint64_t k = 0; k < 4; ++k) b.source->ok(k);
    b.config.bind_options = opts;
    b.config.params.confirm_frames = 1;
    if (jump_threshold_px) b.config.params.jump_threshold_px = 66.0;
    core::Pipeline& p = b.start();
    CHECK(p.open().ok);
    const double cx = p.bound().ref_x_px + 10.0, cy = p.bound().ref_y_px + 5.0;
    for (std::uint64_t k = 0; k < 4; ++k) b.detector->set_at(k, cx, cy);
    Run out;
    ResultChecker check;
    for (int k = 0; k < 4; ++k)
    {
        out.r.push_back(p.step());
        check.check(out.r.back());
    }
    out.bound = p.bound();
    return out;
}

void only_pixels(const result::FrameResult& r)
{
    CHECK(r.vector);
    CHECK_NEAR(r.vector->dx_px, 10.0, 1e-9);
    CHECK_NEAR(r.vector->dy_px, 5.0, 1e-9);
    CHECK(!r.vector->dAzCosEl_arcsec && !r.vector->dEl_arcsec && !r.vector->dAz_arcsec);
    CHECK(r.vector->daz_reason == calibration::DazReason::CalibrationWithheld && !r.vector->arcsec_unreliable);
    CHECK(!r.vector->far_from_center);
}

/// Missing: el camera_id no figura en el JSON. Solo píxeles respecto a frame_center; el seguimiento sigue.
void test_missing()
{
    const Run m = run(series_unknown(), {});
    CHECK(m.bound.state == calibration::CalibrationState::Missing);
    for (const auto& r : m.r)
    {
        CHECK(r.calibration_state == calibration::CalibrationState::Missing && r.reference.name == "frame_center");
        CHECK(r.track_state == TrackState::Tracking && r.vector->freshness == tracking::Freshness::Fresh);
        only_pixels(r);
        // Sin escala ni umbral en píxeles el salto queda desactivado, con aviso en CADA resultado (estados.md §4.5).
        CHECK(r.jump_check == tracking::JumpCheck::Disabled && has_warning(r, "salto"));
        CHECK(has_warning(r, "calibración"));
        CHECK(!r.target_metrics);
    }
    CHECK_NEAR(m.r[0].reference.x_px, 499.5, 1e-9);   // centro de 1000 × 800
    CHECK_NEAR(m.r[0].reference.y_px, 399.5, 1e-9);
    // Con umbral en píxeles configurado se usa (PixelThreshold) y no hay aviso de salto.
    const Run px = run(series_unknown(), {}, true);
    CHECK(px.r[0].jump_check == tracking::JumpCheck::PixelThreshold && !has_warning(px.r[0], "salto"));
}

/// Mismatch: el camera_id existe pero el tamaño no casa con el de la calibración. Los arcsec se retienen.
void test_mismatch()
{
    const Run m = run(make_series("ASI585MC", 6248, 4176, fs::PixelFormat::Mono), {});
    CHECK(m.bound.state == calibration::CalibrationState::Mismatch);
    for (const auto& r : m.r)
    {
        CHECK(r.calibration_state == calibration::CalibrationState::Mismatch);
        CHECK(r.track_state == TrackState::Tracking);
        only_pixels(r);
        CHECK(r.jump_check == tracking::JumpCheck::Disabled);
    }
}

/// MismatchAccepted: accept_mismatch explícito. Se publican los arcsec, marcados como no fiables, y con aviso.
void test_mismatch_accepted()
{
    calibration::BindOptions o;
    o.accept_mismatch = true;
    const Run m = run(make_series("ASI585MC", 6248, 4176, fs::PixelFormat::Mono), o);
    CHECK(m.bound.state == calibration::CalibrationState::MismatchAccepted);
    for (const auto& r : m.r)
    {
        CHECK(r.calibration_state == calibration::CalibrationState::MismatchAccepted);
        CHECK(r.vector && r.vector->dAzCosEl_arcsec && r.vector->dEl_arcsec && r.vector->arcsec_unreliable);
        CHECK(r.jump_check == tracking::JumpCheck::ArcsecScale && has_warning(r, "no fiables"));
    }
}

/// ReferenceUnusable: la referencia pedida no existe. No impide arrancar; se mide respecto a frame_center, con la pedida
/// y el error visibles y sin cambiar de referencia en silencio (estados.md §8 fila 17).
void test_reference_unusable()
{
    calibration::BindOptions o;
    o.reference = "no_existe";
    const Run m = run(series_585(), o);
    CHECK(m.bound.state == calibration::CalibrationState::ReferenceUnusable);
    for (const auto& r : m.r)
    {
        CHECK(r.calibration_state == calibration::CalibrationState::ReferenceUnusable && r.track_state == TrackState::Tracking);
        CHECK(r.reference.name == "frame_center" && r.reference.requested_name && *r.reference.requested_name == "no_existe");
        only_pixels(r);
        CHECK(has_warning(r, "calibración"));
    }
}

/// Opciones imposibles (reduction_k < 1): InvalidOptions, solo píxeles (contrato_salida.md §2, [Decidido, 24/12/2026]).
void test_invalid_options()
{
    calibration::BindOptions o;
    o.reduction_k = 0;
    const Run m = run(series_585(), o);
    CHECK(m.bound.state == calibration::CalibrationState::InvalidOptions);
    for (const auto& r : m.r)
    {
        CHECK(r.calibration_state == calibration::CalibrationState::InvalidOptions && r.track_state == TrackState::Tracking);
        only_pixels(r);
    }
}

/// Con calibración Ready y la misma secuencia, los arcsec sí salen: es lo que distingue a los casos anteriores.
void test_ready_has_arcsec()
{
    const Run m = run(series_585(), {});
    CHECK(m.bound.state == calibration::CalibrationState::Ready);
    CHECK(m.r[0].vector->dAzCosEl_arcsec && m.r[0].vector->dEl_arcsec);
    CHECK(m.r[0].jump_check == tracking::JumpCheck::ArcsecScale && !has_warning(m.r[0], "salto"));
}

/// Sin calibración cargada en absoluto (conjunto vacío): todas las cámaras en Missing, y nada se cierra.
void test_no_calibration_loaded()
{
    Bench b(series_585(), false);
    for (std::uint64_t k = 0; k < 3; ++k) b.source->ok(k);
    b.config.params.confirm_frames = 1;
    core::Pipeline& p = b.start();
    CHECK(p.open().ok);
    b.detector->set_at(0, 100.0, 100.0);
    const result::FrameResult r = p.step();
    CHECK(r.calibration_state == calibration::CalibrationState::Missing && r.vector && r.track_state == TrackState::Tracking);
}

}   // namespace

int main()
{
    test_missing();
    test_mismatch();
    test_mismatch_accepted();
    test_reference_unusable();
    test_invalid_options();
    test_ready_has_arcsec();
    test_no_calibration_loaded();
    std::puts("IT_PipelineCalibration: OK");
    return 0;
}
