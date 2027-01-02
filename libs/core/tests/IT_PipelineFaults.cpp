// Pipeline: señal de montura a mitad de secuencia, fotogramas ilegibles, fin de serie, descartados, series incoherentes,
// haz láser y fallos (detector que lanza, valores no finitos, configuración incompleta). Ningún paso lanza.

// C++ INCLUDES
#include <cstdio>
#include <limits>

// PROJECT INCLUDES
#include "pipeline_support.hpp"

using namespace pt;

namespace
{

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

/// Objetivo fijo en la referencia + (10, 5) en todos los fotogramas indicados.
void target_at(Bench& b, core::Pipeline& p, std::initializer_list<std::uint64_t> ks)
{
    for (const std::uint64_t k : ks) b.detector->set_at(k, p.bound().ref_x_px + 10.0, p.bound().ref_y_px + 5.0);
}

/// Señal de montura activa a mitad de la secuencia (estados.md §6; senales_externas.md §7, fila 19).
void test_mount_signal_mid_sequence()
{
    Bench b(series_585());
    for (std::uint64_t k = 0; k < 14; ++k) b.source->ok(k);
    mount_signal::ManualMount mm = mount_signal::make_manual_mount();
    b.config.mount = std::move(mm.signal);
    core::Pipeline& p = b.start();
    CHECK(p.open().ok);
    for (std::uint64_t k = 0; k < 14; ++k) target_at(b, p, {k});
    ResultChecker check;
    auto step = [&] { auto r = p.step(); check.check(r); return r; };

    for (int k = 0; k < 2; ++k) CHECK(step().track_state == TrackState::Searching);
    CHECK(step().track_state == TrackState::Tracking);   // fotograma 2
    mm.control->set_active(true);
    for (int k = 3; k <= 4; ++k)
    {
        const result::FrameResult r = step();
        CHECK(r.track_state == TrackState::Unstable && r.unstable_causes_mask == kSignal);
        CHECK(r.mount_signal == tracking::MountSignalStatus::Active && !r.mount_link_lost);
        CHECK(r.unstable_causes.size() == 1 && r.unstable_causes[0] == "MountSignal");
        // Con la señal activa nunca se ofrece un vector Fresh; el Held es el del fotograma 2.
        CHECK(r.vector && r.vector->freshness == tracking::Freshness::Held && r.vector->source_frame_index == 2);
        if (k == 3) CHECK(r.transition && r.transition->to == TrackState::Unstable);
    }
    CHECK(b.detector->calls() == 5);   // la detección sigue corriendo con la señal activa (§6.1)
    mm.control->set_active(false);
    // Fotograma 5: desactivación (Settling, holdoff 2); 6 y 7 lo consumen; 8, 9 y 10 estables → Tracking en el 10.
    result::FrameResult r = step();
    CHECK(r.track_state == TrackState::Unstable && r.unstable_causes_mask == kSettling && r.counters.holdoff_remaining == 2);
    CHECK(r.mount_signal == tracking::MountSignalStatus::Inactive);
    CHECK(step().counters.holdoff_remaining == 1);
    CHECK(step().counters.holdoff_remaining == 0);
    for (int k = 8; k <= 9; ++k)
    {
        r = step();
        CHECK(r.track_state == TrackState::Unstable && r.counters.stable_count == k - 7);
    }
    r = step();
    CHECK(r.track_state == TrackState::Tracking && r.vector->freshness == tracking::Freshness::Fresh);
    CHECK(r.vector->source_frame_index == 10 && r.transition && r.transition->from == TrackState::Unstable);
}

/// Fotogramas ilegibles (Corrupt, Timeout) y fin de serie (estados.md §8 filas 6, 7 y 10).
void test_unreadable_and_end()
{
    Bench b(series_585());
    b.source->ok(0).ok(1).ok(2).corrupt(3).timeout().corrupt(5).timeout().ok(7).ok(8).ok(9);
    core::Pipeline& p = b.start();
    CHECK(p.open().ok);
    target_at(b, p, {0, 1, 2, 7, 8, 9});
    ResultChecker check;
    auto step = [&] { auto r = p.step(); check.check(r); return r; };
    for (int k = 0; k < 3; ++k) (void)step();
    // 3.er fotograma (Corrupt): fallo en Tracking, vector Held, input NoImage.
    result::FrameResult r = step();
    CHECK(r.input_status == tracking::InputStatus::NoImage && r.track_state == TrackState::Tracking);
    CHECK(r.counters.miss_count == 1 && r.vector->freshness == tracking::Freshness::Held && r.frame_index == 3);
    CHECK(!r.timestamp_utc && r.time_quality == fs::TimeQuality::Unknown);   // sin fotograma no hay hora
    CHECK(has_warning(r, "corrupto"));
    CHECK(step().counters.miss_count == 2);   // Timeout
    CHECK(step().counters.miss_count == 3);
    r = step();                               // cuarto fallo seguido: Lost por falta de imagen
    CHECK(r.track_state == TrackState::Lost && r.lost_cause == tracking::LostCause::NoImage);
    CHECK(r.transition && r.transition->lost_cause == tracking::LostCause::NoImage);
    CHECK(r.vector && r.vector->freshness == tracking::Freshness::Held && r.vector->source_frame_index == 2);
    // El blanco reaparece: M = 3 detecciones coherentes → Tracking Fresh.
    CHECK(step().track_state == TrackState::Lost);
    CHECK(step().track_state == TrackState::Lost);
    r = step();
    CHECK(r.track_state == TrackState::Tracking && r.vector->freshness == tracking::Freshness::Fresh);
    // Fin de serie: sesión Finished, estado conservado, sin pasar a Lost; los pasos siguientes no cambian nada.
    for (int i = 0; i < 3; ++i)
    {
        r = step();
        CHECK(r.session_state == tracking::SessionState::Finished && r.input_status == tracking::InputStatus::Finished);
        CHECK(r.track_state == TrackState::Tracking && r.vector->freshness == tracking::Freshness::Fresh);
        CHECK(!r.transition);
    }
}

void test_fatal_and_open_failure()
{
    {
        Bench b(series_585());
        b.source->ok(0).ok(1).ok(2).fatal().ok(4);
        core::Pipeline& p = b.start();
        CHECK(p.open().ok);
        target_at(b, p, {0, 1, 2, 4});
        for (int k = 0; k < 3; ++k) (void)p.step();
        result::FrameResult r = p.step();
        CHECK(r.session_state == tracking::SessionState::Failed && r.input_status == tracking::InputStatus::Failed);
        CHECK(r.track_state == TrackState::Tracking && r.vector);   // no es pérdida de blanco
        r = p.step();   // los pasos posteriores no cambian nada
        CHECK(r.session_state == tracking::SessionState::Failed && r.track_state == TrackState::Tracking);
    }
    {
        Bench b(series_585());
        b.source->refuse_open_ = true;
        core::Pipeline& p = b.start();
        const result::FrameResult r = p.step();   // apertura perezosa que falla
        CHECK(r.session_state == tracking::SessionState::Failed && r.input_status == tracking::InputStatus::Failed);
        CHECK(r.track_state == TrackState::Searching && !r.vector && has_warning(r, "no se pudo abrir"));
    }
}

/// Si `open()` falla, la fuente se abre exactamente una vez: ni `step()` ni los pasos siguientes la reabren; un `open()`
/// explícito (serie nueva) sí lo intenta de nuevo.
void test_open_called_once_when_it_fails()
{
    {
        Bench b(series_585());
        b.source->refuse_open_ = true;
        core::Pipeline& p = b.start();
        CHECK(!p.open().ok && b.source->opens == 1);
        for (int k = 0; k < 3; ++k)
        {
            const result::FrameResult r = p.step();
            CHECK(r.session_state == tracking::SessionState::Failed && r.input_status == tracking::InputStatus::Failed);
            if (k == 0) CHECK(has_warning(r, "no se pudo abrir") && has_warning(r, "apertura rechazada"));
        }
        CHECK(b.source->opens == 1);
        b.source->refuse_open_ = false;
        CHECK(p.open().ok && b.source->opens == 2);
    }
    {
        // Apertura perezosa: el primer `step()` abre una sola vez aunque falle.
        Bench b(series_585());
        b.source->refuse_open_ = true;
        core::Pipeline& p = b.start();
        const result::FrameResult r = p.step();
        CHECK(r.session_state == tracking::SessionState::Failed && has_warning(r, "no se pudo abrir"));
        (void)p.step();
        CHECK(b.source->opens == 1);
    }
}

/// Fotogramas descartados (Realtime): un salto de índice suma a `dropped` y no son fallos (estados.md §8 fila 9).
void test_dropped_frames()
{
    Bench b(series_585());
    b.source->ok(0).ok(1).ok(2).ok(6).ok(7);
    core::Pipeline& p = b.start();
    CHECK(p.open().ok);
    target_at(b, p, {0, 1, 2, 6, 7});
    for (int k = 0; k < 3; ++k) (void)p.step();
    result::FrameResult r = p.step();   // índice 6: faltan 3, 4 y 5
    CHECK(r.counters.dropped == 3 && r.counters.miss_count == 0 && r.track_state == TrackState::Tracking);
    CHECK(r.vector->freshness == tracking::Freshness::Fresh && r.frame_index == 6);
    r = p.step();
    CHECK(r.counters.dropped == 3);
}

/// Un fotograma que no casa con la serie (estados.md §9.3) no se usa: fallo con causa SeriesInconsistent.
void test_series_inconsistent()
{
    Bench b(series_585());
    auto other = make_series("ASI585MC", 1920, 1080, fs::PixelFormat::BayerRGGB);   // otro tamaño
    b.source->ok(0).ok(1).ok(2).ok_with(3, other).ok_with(4, other).ok_with(5, other).ok_with(6, other);
    core::Pipeline& p = b.start();
    CHECK(p.open().ok);
    target_at(b, p, {0, 1, 2, 3, 4, 5, 6});
    for (int k = 0; k < 3; ++k) (void)p.step();
    for (int k = 3; k <= 5; ++k)
    {
        const result::FrameResult r = p.step();
        CHECK(r.track_state == TrackState::Tracking && r.counters.miss_count == k - 2);
        CHECK(r.vector->freshness == tracking::Freshness::Held && has_warning(r, "incoherente"));
    }
    const result::FrameResult r = p.step();
    CHECK(r.track_state == TrackState::Lost && r.lost_cause == tracking::LostCause::SeriesInconsistent);
    CHECK(b.detector->calls() == 3);   // esos fotogramas no se usan: el detector ni se llama
}

/// Detector que lanza y valores no finitos: ningún paso lanza y se trata como «sin candidata» con aviso.
void test_detector_faults()
{
    Bench b(series_585());
    for (std::uint64_t k = 0; k < 10; ++k) b.source->ok(k);
    core::Pipeline& p = b.start();
    CHECK(p.open().ok);
    target_at(b, p, {0, 1, 2, 5, 6, 7, 8, 9});
    b.detector->set_throw(3);
    core::DetectionOutcome nan_x;
    nan_x.found = true;
    nan_x.x_px = kNaN;
    nan_x.y_px = 100.0;
    b.detector->set(4, nan_x);
    core::DetectionOutcome inf_y = nan_x;
    inf_y.x_px = 100.0;
    inf_y.y_px = kInf;
    inf_y.fwhm_px = kNaN;
    b.detector->set(9, inf_y);
    ResultChecker check;
    for (int k = 0; k < 3; ++k) check.check(p.step());
    result::FrameResult r = p.step();   // 3: lanza
    check.check(r);
    CHECK(r.track_state == TrackState::Tracking && r.counters.miss_count == 1 && has_warning(r, "detector: excepción"));
    CHECK(r.vector->freshness == tracking::Freshness::Held);
    r = p.step();                       // 4: NaN
    check.check(r);
    CHECK(r.counters.miss_count == 2 && has_warning(r, "no finito") && r.vector->freshness == tracking::Freshness::Held);
    for (int k = 5; k <= 8; ++k) check.check(p.step());
    r = p.step();                       // 9: infinito
    check.check(r);
    CHECK(r.counters.miss_count == 1 && has_warning(r, "no finito") && !r.target_metrics);
}

/// Emborronamiento o cambio global. Con candidata, `Unstable` con su causa (estados.md §8, fila 2). Sin candidata el
/// pipeline también los pasa a la máquina, pero la tabla no los distingue: es un fallo más (fila 3).
void test_image_flags_without_candidate()
{
    for (const bool global : {true, false})
        for (const bool with_candidate : {true, false})
        {
            Bench b(series_585());
            for (std::uint64_t k = 0; k < 4; ++k) b.source->ok(k);
            core::Pipeline& p = b.start();
            CHECK(p.open().ok);
            target_at(b, p, {0, 1, 2});
            core::DetectionOutcome o;
            o.found = with_candidate;
            o.x_px = p.bound().ref_x_px + 10.0;
            o.y_px = p.bound().ref_y_px + 5.0;
            (global ? o.global_change : o.blur) = true;
            b.detector->set(3, o);
            for (int k = 0; k < 3; ++k) (void)p.step();
            const result::FrameResult r = p.step();
            CHECK(r.vector && r.vector->freshness == tracking::Freshness::Held && r.vector->source_frame_index == 2);
            if (with_candidate)
            {
                CHECK(r.track_state == TrackState::Unstable && r.counters.miss_count == 0);
                CHECK(r.unstable_causes.size() == 1 && r.unstable_causes[0] == (global ? "GlobalChange" : "Blur"));
            }
            else
            {
                CHECK(r.track_state == TrackState::Tracking && r.unstable_causes_mask == 0);
                CHECK(r.counters.miss_count == 1);
            }
        }
}

/// Configuración incompleta: sin detector o sin fuente tampoco lanza.
void test_incomplete_config()
{
    {
        Bench b(series_585());
        for (std::uint64_t k = 0; k < 3; ++k) b.source->ok(k);
        b.config.detector.reset();
        core::Pipeline& p = b.start();
        for (int k = 0; k < 3; ++k)
        {
            const result::FrameResult r = p.step();
            CHECK(r.track_state == TrackState::Searching && has_warning(r, "no hay detector"));
        }
    }
    {
        core::PipelineConfig cfg;   // vacía: ni fuente ni detector
        core::Pipeline p(std::move(cfg));
        const result::FrameResult r = p.step();
        CHECK(r.session_state == tracking::SessionState::Failed && has_warning(r, "no hay fuente"));
        p.request_stop();
        p.request_reset(tracking::ResetReason::Operator);
        p.set_bind_options({});
        CHECK(!p.open().ok);
    }
}

/// laser_firing es solo informativa: se publica y no cambia el estado del objetivo (estados.md §6.4).
void test_laser_firing_informative()
{
    auto run = [](bool laser_on, bool configured)
    {
        Bench b(series_585());
        for (std::uint64_t k = 0; k < 6; ++k) b.source->ok(k);
        mount_signal::ManualLaser ml = mount_signal::make_manual_laser();
        if (configured) b.config.laser = std::move(ml.signal);
        core::Pipeline& p = b.start();
        CHECK(p.open().ok);
        for (std::uint64_t k = 0; k < 6; ++k) target_at(b, p, {k});
        if (configured) ml.control->set_active(laser_on);
        std::vector<result::FrameResult> out;
        for (int k = 0; k < 6; ++k) out.push_back(p.step());
        return out;
    };
    const auto none_cfg = run(false, false), on = run(true, true), off = run(false, true);
    for (std::size_t k = 0; k < 6; ++k)
    {
        CHECK(none_cfg[k].laser_firing == tracking::LaserFiringStatus::NotConfigured);
        CHECK(on[k].laser_firing == tracking::LaserFiringStatus::Active);
        CHECK(off[k].laser_firing == tracking::LaserFiringStatus::Inactive);
        CHECK(on[k].track_state == none_cfg[k].track_state && on[k].counters.confirm_count == none_cfg[k].counters.confirm_count);
        CHECK(on[k].vector.has_value() == none_cfg[k].vector.has_value());
    }
}

/// Haz láser (contrato_salida.md §2): punta, punto de apuntado y corrección.
void test_laser_beam()
{
    // Offset (0, 0), calibración lista: corrección de la punta al objeto, con arcsec, referencia «aim_point».
    {
        Bench b(series_585());
        for (std::uint64_t k = 0; k < 4; ++k) b.source->ok(k);
        b.config.params.confirm_frames = 1;
        core::Pipeline& p = b.start();
        CHECK(p.open().ok);
        const double ox = p.bound().ref_x_px + 10.0, oy = p.bound().ref_y_px + 5.0;
        core::DetectionOutcome o;
        o.found = true; o.x_px = ox; o.y_px = oy;
        o.beam = core::BeamDetection{ox - 30.0, oy + 12.0};
        b.detector->set(0, o);
        o.beam.reset();
        b.detector->set(1, o);                       // sin haz
        core::DetectionOutcome only_beam;            // sin objeto en este fotograma, pero con haz: usa el vector retenido
        only_beam.beam = core::BeamDetection{ox - 30.0, oy + 12.0};
        b.detector->set(2, only_beam);
        const result::FrameResult r0 = p.step();
        CHECK(r0.laser_beam.beam_seen && r0.laser_beam.tip_x_px && *r0.laser_beam.tip_x_px == ox - 30.0);
        CHECK(r0.laser_beam.aim_x_px && *r0.laser_beam.aim_x_px == ox && *r0.laser_beam.aim_y_px == oy);
        CHECK(r0.laser_beam.correction_reason == result::CorrectionReason::None && r0.laser_beam.correction);
        CHECK_NEAR(r0.laser_beam.correction->dx_px, -30.0, 1e-9);   // punta − punto de apuntado
        CHECK_NEAR(r0.laser_beam.correction->dy_px, 12.0, 1e-9);
        CHECK(r0.laser_beam.correction->reference_used == "aim_point" && r0.laser_beam.correction->sky);
        const result::FrameResult r1 = p.step();
        CHECK(!r1.laser_beam.beam_seen && r1.laser_beam.correction_reason == result::CorrectionReason::NoBeam);
        CHECK(!r1.laser_beam.correction && !r1.laser_beam.tip_x_px);
        const result::FrameResult r2 = p.step();      // objeto = el último vector retenido
        CHECK(r2.laser_beam.beam_seen && r2.laser_beam.correction_reason == result::CorrectionReason::None);
        CHECK(r2.laser_beam.aim_x_px && *r2.laser_beam.aim_x_px == ox);
    }
    // Offset distinto de (0, 0): el punto de apuntado se desplaza (sky_to_px) y la corrección cambia.
    {
        Bench b(series_585());
        b.source->ok(0);
        b.config.params.confirm_frames = 1;
        b.config.aim_offset = result::AimOffsetOutput{-3.0, -4.0};
        core::Pipeline& p = b.start();
        CHECK(p.open().ok);
        const double ox = p.bound().ref_x_px, oy = p.bound().ref_y_px;
        core::DetectionOutcome o;
        o.found = true; o.x_px = ox; o.y_px = oy;
        o.beam = core::BeamDetection{ox + 40.0, oy};
        b.detector->set(0, o);
        const result::FrameResult r = p.step();
        CHECK(r.laser_beam.aim_offset_arcsec.daz_cos_el == -3.0 && r.laser_beam.aim_offset_arcsec.del == -4.0);
        CHECK(r.laser_beam.aim_x_px && (*r.laser_beam.aim_x_px != ox || *r.laser_beam.aim_y_px != oy));
        CHECK(r.laser_beam.correction_reason == result::CorrectionReason::None && r.laser_beam.correction);
        // Distancia del offset ≈ 5″ = 66 px: el punto de apuntado está lejos de la referencia en píxeles.
        CHECK_NEAR(std::hypot(*r.laser_beam.aim_x_px - ox, *r.laser_beam.aim_y_px - oy), 5.0 / 0.0758, 1e-6);
    }
    // Sin calibración: con offset (0, 0) la corrección sale solo en píxeles; con offset distinto, NoCalibration.
    for (const bool zero : {true, false})
    {
        Bench b(series_unknown());
        b.source->ok(0);
        b.config.params.confirm_frames = 1;
        if (!zero) b.config.aim_offset = result::AimOffsetOutput{2.0, 1.0};
        core::Pipeline& p = b.start();
        CHECK(p.open().ok);
        core::DetectionOutcome o;
        o.found = true; o.x_px = 300.0; o.y_px = 200.0;
        o.beam = core::BeamDetection{320.0, 210.0};
        b.detector->set(0, o);
        const result::FrameResult r = p.step();
        if (zero)
        {
            CHECK(r.laser_beam.correction_reason == result::CorrectionReason::None && r.laser_beam.correction);
            CHECK_NEAR(r.laser_beam.correction->dx_px, 20.0, 1e-9);
            CHECK(!r.laser_beam.correction->sky);
        }
        else
        {
            CHECK(r.laser_beam.correction_reason == result::CorrectionReason::NoCalibration && !r.laser_beam.correction);
            CHECK(r.laser_beam.beam_seen && !r.laser_beam.aim_x_px);
        }
    }
    // Sin objeto ni vector retenido: NoTarget.
    {
        Bench b(series_585());
        b.source->ok(0);
        core::Pipeline& p = b.start();
        CHECK(p.open().ok);
        core::DetectionOutcome o;
        o.beam = core::BeamDetection{10.0, 10.0};
        b.detector->set(0, o);
        const result::FrameResult r = p.step();
        CHECK(r.laser_beam.beam_seen && r.laser_beam.correction_reason == result::CorrectionReason::NoTarget);
        CHECK(!r.laser_beam.correction && !r.vector);
    }
}

/// Estrellas y métricas del detector pasan al resultado; fwhm_arcsec solo con escala utilizable.
void test_metrics_and_stars()
{
    for (const bool calibrated : {true, false})
    {
        Bench b(calibrated ? series_585() : series_unknown());
        b.source->ok(0);
        b.config.params.confirm_frames = 1;
        core::Pipeline& p = b.start();
        CHECK(p.open().ok);
        core::DetectionOutcome o;
        o.found = true; o.x_px = 120.0; o.y_px = 130.0;
        o.fwhm_px = 36.0; o.peak_adu = 255.0; o.saturated = true;
        o.stars = {result::StarDetection{10.0, 20.0, 1.5}, result::StarDetection{30.0, 40.0, std::nullopt}};
        b.detector->set(0, o);
        const result::FrameResult r = p.step();
        CHECK(r.target_metrics && *r.target_metrics->fwhm_px == 36.0 && r.target_metrics->saturated);
        CHECK(r.target_metrics->peak_adu && *r.target_metrics->peak_adu == 255.0);
        CHECK(r.target_metrics->fwhm_arcsec.has_value() == calibrated);
        if (calibrated) CHECK_NEAR(*r.target_metrics->fwhm_arcsec, 36.0 * 0.0758, 1e-9);
        CHECK(r.stars.size() == 2 && r.stars[1].x_px == 30.0 && !r.stars[1].fwhm_px);
    }
}

/// Reinicio del operador y parada: request_reset → Searching con resets + 1; request_stop → Finished.
void test_reset_and_stop()
{
    Bench b(series_585());
    for (std::uint64_t k = 0; k < 8; ++k) b.source->ok(k);
    core::Pipeline& p = b.start();
    CHECK(p.open().ok);
    target_at(b, p, {0, 1, 2, 3, 4, 5, 6, 7});
    for (int k = 0; k < 3; ++k) (void)p.step();
    p.request_reset(tracking::ResetReason::Operator);
    result::FrameResult r = p.step();   // el fotograma del reinicio se procesa ya en la serie nueva
    CHECK(r.track_state == TrackState::Searching && r.counters.resets == 1 && !r.vector);
    CHECK(r.transition && r.transition->reset == tracking::ResetReason::Operator);
    p.request_stop();
    r = p.step();
    CHECK(r.session_state == tracking::SessionState::Finished && r.input_status == tracking::InputStatus::Finished);
}

}   // namespace

int main()
{
    test_mount_signal_mid_sequence();
    test_unreadable_and_end();
    test_fatal_and_open_failure();
    test_open_called_once_when_it_fails();
    test_dropped_frames();
    test_series_inconsistent();
    test_detector_faults();
    test_image_flags_without_candidate();
    test_incomplete_config();
    test_laser_firing_informative();
    test_laser_beam();
    test_metrics_and_stars();
    test_reset_and_stop();
    std::puts("IT_PipelineFaults: OK");
    return 0;
}
