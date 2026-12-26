// Utilidades de los tests de la máquina de estados: entradas sintéticas, un banco de pruebas que comprueba los invariantes
// I1 a I6 (estados.md §7.3) en CADA paso, y atajos para llevar la máquina a cada estado.

#pragma once

// C++ INCLUDES
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

// PROJECT INCLUDES
#include "check.h"
#include "degoras/core/tracking_machine.hpp"

namespace tt
{

using namespace degoras::tracking;
namespace cal = degoras::calibration;
using frame_source::ReadStatus;

constexpr std::uint8_t kSignal = static_cast<std::uint8_t>(UnstableCause::MountSignal);
constexpr std::uint8_t kJump = static_cast<std::uint8_t>(UnstableCause::Jump);
constexpr std::uint8_t kBlur = static_cast<std::uint8_t>(UnstableCause::Blur);
constexpr std::uint8_t kGlobal = static_cast<std::uint8_t>(UnstableCause::GlobalChange);
constexpr std::uint8_t kSettling = static_cast<std::uint8_t>(UnstableCause::Settling);

/// Parámetros de las pruebas: valores distintos entre sí para que cada contador se distinga de los demás.
/// M = 3, N = 4, S = 3, holdoff = 2, timeout de inestabilidad = 12, G = 2, J = 5″ (con escala 1 ″/px: 5 px).
inline Params test_params()
{
    Params p;
    p.confirm_frames = 3;
    p.lose_frames = 4;
    p.settle_frames = 3;
    p.post_signal_holdoff_frames = 2;
    p.unstable_timeout_frames = 12;
    p.max_gap_for_jump = 2;
    p.jump_threshold_arcsec = 5.0;
    p.confirm_radius_arcsec = 5.0;
    return p;
}

/// Un paso: lo que se cambia respecto a «fotograma normal con candidata en (100, 100)».
struct Opt
{
    ReadStatus read = ReadStatus::Ok;
    bool cand = true;
    double x = 100.0, y = 100.0;
    bool blur = false, glob = false, series = false;
    MountSignalStatus mount = MountSignalStatus::Inactive;
    bool link_lost = false;
    std::optional<double> scale = 1.0;     // arcsec por píxel; 1 → J = 5 px
    cal::CalibrationState calibration = cal::CalibrationState::Ready;
    int skip = 0;                          // fotogramas descartados antes de este
    std::optional<ResetReason> reset;
    std::optional<frame_source::FrameTime> time;
    bool no_daz = false;                   // la candidata llega sin dAz (fila 18)
};

inline Opt none() { Opt o; o.cand = false; return o; }
inline Opt at_px(double x, double y = 100.0) { Opt o; o.x = x; o.y = y; return o; }
inline Opt read_status(ReadStatus s) { Opt o; o.read = s; o.cand = false; return o; }
inline Opt signal(bool active, bool with_cand = true)
{
    Opt o; o.mount = active ? MountSignalStatus::Active : MountSignalStatus::Inactive; o.cand = with_cand; return o;
}

inline cal::Deviation make_deviation(double x, double y, bool no_daz = false)
{
    cal::Deviation d;
    d.dx_px = x - 100.0;
    d.dy_px = y - 100.0;
    d.reference_used = "frame_center";
    cal::SkyOffset s;
    s.dAzCosEl_arcsec = d.dx_px;
    s.dEl_arcsec = -d.dy_px;
    if (no_daz) s.daz_reason = cal::DazReason::ElevationUnavailable;
    else { s.dAz_arcsec = d.dx_px * 1.1; s.daz_reason = cal::DazReason::None; }
    d.sky = s;
    return d;
}

inline StepInput make_input(const Opt& o, std::uint64_t index)
{
    StepInput in;
    in.read = o.read;
    in.index = index;
    in.time = o.time;
    if (o.cand) in.candidate = Candidate{o.x, o.y, make_deviation(o.x, o.y, o.no_daz)};
    in.blur_flag = o.blur;
    in.global_change_flag = o.glob;
    in.series_inconsistent = o.series;
    in.mount = o.mount;
    in.mount_link_lost = o.link_lost;
    in.scale_arcsec_per_px = o.scale;
    in.calibration = o.calibration;
    in.reset = o.reset;
    return in;
}

/// Comprueba I1 a I6 y que los contadores no sean negativos. Se llama con cada resultado.
class InvariantChecker
{
public:
    void check(const StepInput& in, const StepResult& r, bool rebound = false)
    {
        const bool terminal = r.session != SessionState::Running;
        const bool reset = in.reset.has_value();
        if (reset) had_vector_ = false;

        // I1: Fresh solo en Tracking, con edad 0 y (si el paso no es de fin de sesión) con medida de este fotograma.
        if (r.vector && r.vector->freshness == Freshness::Fresh)
        {
            CHECK(r.state == TrackState::Tracking);
            CHECK(r.vector->age_frames == 0);
            CHECK(!r.vector->stale);
            if (!terminal) CHECK(in.read == ReadStatus::Ok && in.candidate &&
                                  !(in.mount == MountSignalStatus::Active && !in.mount_link_lost));
        }
        // I2: en Unstable y Lost el vector no cambia salvo su edad (y stale).
        if (prev_ && prev_->vector && r.vector && !reset && !rebound &&
            (prev_->state == TrackState::Unstable || prev_->state == TrackState::Lost) &&
            (r.state == TrackState::Unstable || r.state == TrackState::Lost))
        {
            CHECK(prev_->vector->centroid_x_px == r.vector->centroid_x_px);
            CHECK(prev_->vector->centroid_y_px == r.vector->centroid_y_px);
            CHECK(prev_->vector->deviation.dx_px == r.vector->deviation.dx_px);
            CHECK(prev_->vector->deviation.dy_px == r.vector->deviation.dy_px);
            CHECK(prev_->vector->source_frame_index == r.vector->source_frame_index);
            CHECK(r.vector->freshness == Freshness::Held);
        }
        // I3: sin valor previo, el vector está ausente (nunca a cero).
        if (!r.vector) CHECK(!had_vector_);
        if (r.vector) had_vector_ = true;
        // I5: con la señal activa nunca se ofrece Fresh.
        if (in.mount == MountSignalStatus::Active && !in.mount_link_lost && r.vector && !terminal)
            CHECK(r.vector->freshness == Freshness::Held);
        // I6: nada de NaN ni infinito en lo publicado.
        if (r.vector)
        {
            const auto& v = *r.vector;
            CHECK(std::isfinite(v.centroid_x_px) && std::isfinite(v.centroid_y_px));
            CHECK(std::isfinite(v.deviation.dx_px) && std::isfinite(v.deviation.dy_px));
            if (v.age_s) CHECK(std::isfinite(*v.age_s));
            if (v.deviation.sky)
            {
                for (const auto& o : {v.deviation.sky->dAzCosEl_arcsec, v.deviation.sky->dEl_arcsec, v.deviation.sky->dAz_arcsec})
                    if (o) CHECK(std::isfinite(*o));
            }
        }
        // Contadores no negativos y avisos con el salto desactivado (§4.5).
        const Counters& c = r.counters;
        CHECK(c.confirm_count >= 0 && c.miss_count >= 0 && c.stable_count >= 0 && c.holdoff_remaining >= 0);
        if (r.jump_check == JumpCheck::Disabled) CHECK(!r.warnings.empty());
        // El estado Unstable lleva su máscara; los demás, no. Lost lleva causa; los demás, no.
        if (r.state != TrackState::Unstable) CHECK(r.unstable_causes == 0);
        if (r.state == TrackState::Unstable) CHECK(r.unstable_causes != 0);   // nunca sin causa [Decidido, 26/12/2026]
        if (r.state != TrackState::Lost) CHECK(r.lost_cause == LostCause::None);
        if (r.state == TrackState::Lost) CHECK(r.lost_cause != LostCause::None);
        // Solo hay transición si cambia el estado o hay un reinicio, y solo las de la tabla de §8.
        if (r.transition)
        {
            const Transition& t = *r.transition;
            CHECK(t.reset.has_value() || t.from != t.to);
            CHECK(t.to == r.state);
            if (!t.reset)
            {
                const bool ok = (t.from == TrackState::Searching && t.to == TrackState::Tracking) ||
                                (t.from == TrackState::Tracking && (t.to == TrackState::Unstable || t.to == TrackState::Lost)) ||
                                (t.from == TrackState::Unstable && (t.to == TrackState::Tracking || t.to == TrackState::Lost)) ||
                                (t.from == TrackState::Lost && t.to == TrackState::Tracking);
                CHECK(ok);
            }
            else CHECK(t.to == TrackState::Searching);
        }
        else if (prev_ && !terminal) CHECK(prev_->state == r.state);
        prev_ = r;
    }
    void forget_vector() { had_vector_ = false; }
    void mark_rebound() { prev_.reset(); }

private:
    std::optional<StepResult> prev_;
    bool had_vector_ = false;
};

/// Banco de pruebas: una máquina, un índice que avanza y la comprobación de invariantes en cada paso.
class Rig
{
public:
    explicit Rig(Params p = test_params(), Mode m = Mode::Stars) : machine(m, std::move(p)) {}

    StepResult go(const Opt& o = {})
    {
        index += 1 + static_cast<std::uint64_t>(o.skip);
        const StepInput in = make_input(o, index);
        last = machine.step(in);
        inv.check(in, last);
        return last;
    }
    /// Entrada ya construida (valores no finitos, índices raros...). Comprueba también los invariantes.
    StepResult go_raw(const StepInput& in)
    {
        last = machine.step(in);
        inv.check(in, last);
        return last;
    }
    StepResult go_n(int n, const Opt& o = {})
    {
        for (int i = 0; i < n; ++i) go(o);
        return last;
    }
    void rebind(const cal::Deviation& d)
    {
        machine.rebind(d);
        inv.mark_rebound();
    }

    TrackingMachine machine;
    InvariantChecker inv;
    std::uint64_t index = 1000;
    StepResult last;
};

/// Lleva una máquina nueva al estado pedido, con el vector del objetivo en (100, 100).
///  - Tracking: M = 3 detecciones coherentes.
///  - Unstable: Tracking y un fotograma emborronado (causa Blur, sin holdoff, estables = 0).
///  - Lost: Tracking y N = 4 fotogramas sin candidata (TargetNotFound).
inline Rig make(TrackState s)
{
    Rig r;
    if (s == TrackState::Searching) return r;
    r.go_n(3);
    CHECK(r.last.state == TrackState::Tracking);
    if (s == TrackState::Unstable)
    {
        Opt o; o.blur = true;
        r.go(o);
        CHECK(r.last.state == TrackState::Unstable && r.last.unstable_causes == kBlur);
    }
    else if (s == TrackState::Lost)
    {
        r.go_n(4, none());
        CHECK(r.last.state == TrackState::Lost && r.last.lost_cause == LostCause::TargetNotFound);
    }
    return r;
}

/// Unstable con el holdoff pendiente: Tracking, señal activa y señal que se desactiva (fila 19). Deja el holdoff en 2.
inline Rig make_settling()
{
    Rig r = make(TrackState::Tracking);
    r.go(signal(true));
    CHECK(r.last.state == TrackState::Unstable && r.last.unstable_causes == kSignal);
    r.go(signal(false));   // el fotograma de la desactivación inicia el holdoff pero no lo consume
    CHECK(r.last.counters.holdoff_remaining == 2 && r.last.unstable_causes == kSettling);
    return r;
}

inline const char* name(TrackState s)
{
    switch (s)
    {
        case TrackState::Searching: return "Searching";
        case TrackState::Tracking: return "Tracking";
        case TrackState::Unstable: return "Unstable";
        case TrackState::Lost: return "Lost";
    }
    return "?";
}

}   // namespace tt
