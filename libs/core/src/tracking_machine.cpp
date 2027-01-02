/// @file tracking_machine.cpp
/// Implementación de la máquina de estados del seguimiento (docs/diseno/estados.md). Las filas de la tabla de §8 se
/// citan como «fila N». Todo lo que el contrato no fija va marcado como SUPUESTO.

// C++ INCLUDES
#include <algorithm>    // std::max
#include <chrono>       // std::chrono::duration
#include <cmath>        // std::isfinite, std::hypot

// PROJECT INCLUDES
#include "degoras/core/tracking_machine.hpp"

// NAMESPACES
namespace degoras::tracking
{

namespace
{

constexpr std::uint8_t kSignal = static_cast<std::uint8_t>(UnstableCause::MountSignal);
constexpr std::uint8_t kJump = static_cast<std::uint8_t>(UnstableCause::Jump);
constexpr std::uint8_t kBlur = static_cast<std::uint8_t>(UnstableCause::Blur);
constexpr std::uint8_t kGlobal = static_cast<std::uint8_t>(UnstableCause::GlobalChange);
constexpr std::uint8_t kSettling = static_cast<std::uint8_t>(UnstableCause::Settling);

bool finite_pos(double v) noexcept { return std::isfinite(v) && v > 0.0; }

/// I6: nada de NaN ni infinito en lo publicado.
bool finite_deviation(const calibration::Deviation& d) noexcept
{
    return std::isfinite(d.dx_px) && std::isfinite(d.dy_px);
}

/// Si el cielo trae algún valor no finito se descarta entero (queda solo en píxeles). SUPUESTO: la máquina no
/// convierte (§1), pero tampoco puede publicar un NaN (I6, §11).
void sanitize_sky(calibration::Deviation& d) noexcept
{
    if (!d.sky) return;
    const auto bad = [](const std::optional<double>& v) { return v && !std::isfinite(*v); };
    if (bad(d.sky->dAzCosEl_arcsec) || bad(d.sky->dEl_arcsec) || bad(d.sky->dAz_arcsec)) d.sky.reset();
}

}   // namespace

// ---------------------------------------------------------------------------------------------------------------------
// PARÁMETROS

Params Params::defaults(Mode mode) noexcept
{
    Params p;   // M = 3, N = 5 (estrellas, §4.5)
    if (mode == Mode::Satellite)
    {
        p.confirm_frames = 5;
        p.lose_frames = 10;
    }
    else if (mode == Mode::Beam)
    {
        p.lose_frames.reset();   // [Propuesta] §4.5 y §7.5: el haz no se declara perdido por no verlo
    }
    return p;
}

// ---------------------------------------------------------------------------------------------------------------------
// CLASIFICACIÓN DEL FOTOGRAMA DEL PASO

/// Lo que se deduce de un StepInput antes de decidir nada.
struct TrackingMachine::Frame
{
    std::uint64_t index = 0;
    bool ok = false;                 // read == Ok
    bool no_image = false;           // Corrupt o Timeout
    bool series_bad = false;         // Ok con series_inconsistent: el fotograma no se usa (§9.3)
    bool usable = false;             // Ok, sin aviso de serie y con candidata finita
    double x = 0.0, y = 0.0;
    const Candidate* cand = nullptr;
    std::uint8_t image_mask = 0;     // Jump | Blur | GlobalChange de este fotograma (solo si usable)
    std::uint8_t maneuver_mask = 0;  // Blur | GlobalChange de un Ok SIN candidata (ni aviso de serie): fila 3b
    bool coherent = true;            // coherente con la candidata anterior (§4.1)
    bool active = false;             // señal de montura efectivamente activa
    bool edge = false;               // la señal acaba de desactivarse (fila 19)
    std::uint64_t clock_delta = 1;   // lo que avanza el reloj de inestabilidad (§4.3)
};

// ---------------------------------------------------------------------------------------------------------------------
// CONSTRUCCIÓN

TrackingMachine::TrackingMachine(Mode mode, Params params) noexcept : mode_(mode), params_(std::move(params))
{
    try
    {
        const Params def = Params::defaults(mode);
        const auto fix = [this](const char* name) { param_warnings_.push_back(std::string("parámetro corregido: ") + name); };
        // Un parámetro imposible se sustituye y se avisa en cada resultado: nunca se cierra ni se calla.
        if (params_.confirm_frames < 1) { params_.confirm_frames = 1; fix("confirm_frames"); }
        if (params_.settle_frames < 1) { params_.settle_frames = 1; fix("settle_frames"); }
        if (params_.post_signal_holdoff_frames < 0) { params_.post_signal_holdoff_frames = 0; fix("post_signal_holdoff_frames"); }
        if (params_.lose_frames && *params_.lose_frames < 1) { params_.lose_frames = 1; fix("lose_frames"); }
        if (params_.unstable_timeout_frames < 1) { params_.unstable_timeout_frames = 1; fix("unstable_timeout_frames"); }
        if (params_.max_gap_for_jump < 0) { params_.max_gap_for_jump = 0; fix("max_gap_for_jump"); }
        if (!finite_pos(params_.jump_threshold_arcsec)) { params_.jump_threshold_arcsec = def.jump_threshold_arcsec; fix("jump_threshold_arcsec"); }
        if (!finite_pos(params_.confirm_radius_arcsec)) { params_.confirm_radius_arcsec = params_.jump_threshold_arcsec; fix("confirm_radius_arcsec"); }
        const auto drop_opt = [&fix](std::optional<double>& v, const char* name, bool allow_zero)
        {
            if (v && !(std::isfinite(*v) && (allow_zero ? *v >= 0.0 : *v > 0.0))) { v.reset(); fix(name); }
        };
        drop_opt(params_.jump_threshold_px, "jump_threshold_px", false);
        drop_opt(params_.confirm_radius_px, "confirm_radius_px", false);
        drop_opt(params_.stale_after_s, "stale_after_s", true);
        drop_opt(params_.frame_period_s, "frame_period_s", false);
        if (params_.stale_after_frames && *params_.stale_after_frames < 0) { params_.stale_after_frames.reset(); fix("stale_after_frames"); }
    }
    catch (...) {}
}

// ---------------------------------------------------------------------------------------------------------------------
// INTERFAZ PÚBLICA

StepResult TrackingMachine::step(const StepInput& input) noexcept
{
    try
    {
        return step_impl(input);
    }
    catch (...)
    {
        // Barrera: nunca sale una excepción (§11). Se devuelve el estado conservado.
        StepResult r;
        r.state = state_;
        r.unstable_causes = causes_;
        r.lost_cause = lost_cause_;
        r.session = session_;
        r.counters = counters_;
        return r;
    }
}

void TrackingMachine::rebind(const calibration::Deviation& deviation) noexcept
{
    try
    {
        if (!held_ || !finite_deviation(deviation)) return;
        held_->vector.deviation = deviation;
        sanitize_sky(held_->vector.deviation);
    }
    catch (...) {}
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO

StepResult TrackingMachine::step_impl(const StepInput& in)
{
    const TrackState state0 = state_;
    std::optional<ResetReason> reset_done;
    fresh_now_ = false;

    // Fila 12: el reinicio manda sobre todo lo demás. SUPUESTO: el mismo fotograma se procesa ya en la serie nueva.
    if (in.reset)
    {
        apply_reset(*in.reset);
        reset_done = in.reset;
    }

    // Filas 10 y 11: con la sesión terminada nada cambia (§3.2). EndOfSource y Fatal no son pérdida de blanco.
    if (session_ != SessionState::Running)
        return build_result(in.mount_link_lost, session_ == SessionState::Finished ? InputStatus::Finished : InputStatus::Failed);
    if (in.read == frame_source::ReadStatus::EndOfSource || in.read == frame_source::ReadStatus::Fatal)
    {
        const bool fatal = in.read == frame_source::ReadStatus::Fatal;
        session_ = fatal ? SessionState::Failed : SessionState::Finished;
        StepResult r = build_result(in.mount_link_lost, fatal ? InputStatus::Failed : InputStatus::Finished);
        if (reset_done) r.transition = Transition{state0, state_, 0, LostCause::None, reset_done};
        return r;
    }

    // ---- Clasificación del fotograma ----
    Frame f;
    f.index = in.index;
    f.ok = in.read == frame_source::ReadStatus::Ok;
    f.no_image = !f.ok;   // aquí solo quedan Corrupt y Timeout
    f.series_bad = f.ok && in.series_inconsistent;

    // Fila 9: los huecos de índice son descartados (neutros). SUPUESTO: un índice que no avanza no cuenta como hueco.
    // SUPUESTO: un salto de índice absurdo (más de 2^32 fotogramas) se acota, para que los contadores no den la vuelta.
    constexpr std::uint64_t kMaxGap = std::uint64_t{1} << 32;
    std::uint64_t delta = 0;
    if (last_index_ && in.index > *last_index_) delta = std::min(in.index - *last_index_, kMaxGap);
    if (delta > 1) counters_.dropped += delta - 1;
    // §4.3: el reloj avanza por el salto de índice; un Timeout suma 1 (SUPUESTO). SUPUESTO: nunca menos de 1 por paso.
    f.clock_delta = (in.read == frame_source::ReadStatus::Timeout) ? 1 : std::max<std::uint64_t>(delta, 1);

    // Señal de montura (§6): se evalúa antes que la lectura. Un corte del enlace más largo que el plazo se trata como
    // inactiva (fila 21); si estaba activa, equivale a una desactivación (fila 19).
    f.active = in.mount == MountSignalStatus::Active && !in.mount_link_lost;
    f.edge = prev_signal_active_ && !f.active;

    // Candidata: un centroide o un desvío no finitos equivalen a «sin candidata» (§11, [Decidido]).
    if (f.ok && !f.series_bad && in.candidate && std::isfinite(in.candidate->x_px) && std::isfinite(in.candidate->y_px) &&
        finite_deviation(in.candidate->deviation))
    {
        f.usable = true;
        f.cand = &*in.candidate;
        f.x = in.candidate->x_px;
        f.y = in.candidate->y_px;
    }

    // Fila 3b: un Ok sin candidata pero con emborronamiento o cambio global es un fotograma de maniobra, no un fallo
    // (D5, D6). Un aviso de serie sigue siendo la fila 5. SUPUESTO: un centroide o desvío no finito cuenta como «sin
    // candidata» (§11) y, con marcas, también es 3b.
    if (f.ok && !f.series_bad && !f.usable)
    {
        if (in.blur_flag) f.maneuver_mask |= kBlur;
        if (in.global_change_flag) f.maneuver_mask |= kGlobal;
    }

    // Criterio de salto (§4.5): con escala manda el umbral en arcsec; sin ella, el de píxeles; sin ninguno, desactivado.
    const bool have_scale = in.scale_arcsec_per_px && finite_pos(*in.scale_arcsec_per_px);
    jump_check_ = have_scale ? JumpCheck::ArcsecScale
                             : (params_.jump_threshold_px ? JumpCheck::PixelThreshold : JumpCheck::Disabled);

    // Fila 19, en todos los estados: las posiciones anteriores a la maniobra no son comparables con las posteriores.
    // SUPUESTO: se olvida la candidata anterior, para que el primer fotograma tras la maniobra no cuente como salto.
    if (f.edge)
    {
        prev_centroid_.reset();
        if (state_ == TrackState::Searching || state_ == TrackState::Lost)
        {
            counters_.confirm_count = counters_.miss_count = counters_.stable_count = counters_.holdoff_remaining = 0;
            fail_no_image_ = fail_series_ = 0;
        }
    }

    if (f.usable)
    {
        if (f.ok && in.blur_flag) f.image_mask |= kBlur;
        if (f.ok && in.global_change_flag) f.image_mask |= kGlobal;
        if (prev_centroid_ && jump_check_ != JumpCheck::Disabled)
        {
            const double dist_px = std::hypot(f.x - prev_centroid_->first, f.y - prev_centroid_->second);
            // §5.2: con un hueco de más de G fotogramas el salto no se juzga.
            const std::uint64_t gap = in.index > prev_cand_index_ ? in.index - prev_cand_index_ - 1 : 0;
            if (gap <= static_cast<std::uint64_t>(params_.max_gap_for_jump))
            {
                const bool jump = have_scale ? dist_px * *in.scale_arcsec_per_px > params_.jump_threshold_arcsec
                                             : dist_px > *params_.jump_threshold_px;
                if (jump) f.image_mask |= kJump;
            }
        }
        // Coherencia de la confirmación (§4.1). Sin escala ni radio en píxeles no se comprueba (§4.5).
        if (prev_centroid_)
        {
            const double dist_px = std::hypot(f.x - prev_centroid_->first, f.y - prev_centroid_->second);
            if (have_scale) f.coherent = dist_px * *in.scale_arcsec_per_px <= params_.confirm_radius_arcsec;
            else if (params_.confirm_radius_px) f.coherent = dist_px <= *params_.confirm_radius_px;
        }
    }

    // ---- Dispatch por estado ----
    switch (state_)
    {
        case TrackState::Searching:
        case TrackState::Lost:   search_step(f); break;
        case TrackState::Tracking: tracking_step(f); break;
        case TrackState::Unstable: unstable_step(f); break;
    }

    // ---- Historial ----
    // La candidata «solo se dibuja» con la señal activa: no alimenta el historial (§6.1).
    if (f.usable && !f.active)
    {
        prev_centroid_ = std::make_pair(f.x, f.y);
        prev_cand_index_ = in.index;
    }
    prev_signal_active_ = f.active;
    last_index_ = in.index;
    last_time_ = in.time;
    if (held_ && fresh_now_) held_->time = in.time;   // hora del fotograma de origen (§7.1)
    if (held_) held_->vector.freshness = fresh_now_ ? Freshness::Fresh : Freshness::Held;

    StepResult r = build_result(in.mount_link_lost, f.no_image ? InputStatus::NoImage : InputStatus::Ok);
    if (reset_done || state_ != state0)
    {
        r.transition = Transition{state0, state_, static_cast<std::uint8_t>(state_ == TrackState::Unstable ? causes_ : 0),
                                  state_ == TrackState::Lost ? lost_cause_ : LostCause::None, reset_done};
    }
    return r;
}

// ---------------------------------------------------------------------------------------------------------------------
// ESTADOS

void TrackingMachine::register_failure(const Frame& f)
{
    ++counters_.miss_count;
    if (f.no_image) ++fail_no_image_;
    if (f.series_bad) ++fail_series_;
}

void TrackingMachine::search_step(const Frame& f)
{
    // Filas 4 y 8: con la señal activa los contadores se congelan y no hay transición ni vector.
    if (f.active) return;
    // Filas 6 y 7: Corrupt y Timeout son neutros en Searching y Lost.
    if (f.no_image) return;
    // Filas 3a, 3b y 5: sin candidata (con o sin marcas, o con aviso de serie) la cuenta se pone a 0.
    if (!f.usable) { counters_.confirm_count = 0; return; }
    // Fila 2: emborronamiento o cambio global → 0; salto → esta candidata es la primera.
    if (f.image_mask & (kBlur | kGlobal)) { counters_.confirm_count = 0; return; }
    if (f.image_mask & kJump) { counters_.confirm_count = 1; }
    // Fila 1: +1 si es coherente con la anterior; si no, reinicia con ella como primera.
    else if (counters_.confirm_count > 0 && f.coherent) { ++counters_.confirm_count; }
    else { counters_.confirm_count = 1; }

    if (counters_.confirm_count >= params_.confirm_frames) enter_tracking(f);
}

void TrackingMachine::tracking_step(const Frame& f)
{
    // Filas 4 y 8: la señal activa tiene prioridad absoluta (§6.1). El fotograma no se usa.
    if (f.active) { enter_unstable(kSignal, true); return; }

    // Fila 2: fotograma estable o no.
    if (f.usable)
    {
        if (f.image_mask != 0) { enter_unstable(f.image_mask, false); return; }
        enter_tracking(f);   // fila 1: sigue en Tracking, pero actualiza el vector y borra los fallos
        return;
    }

    // Fila 3b: sin candidata pero con emborronamiento o cambio global → Unstable, como la fila 2 sin el caso de salto.
    if (f.maneuver_mask != 0) { enter_unstable(f.maneuver_mask, false); return; }

    // Filas 3a, 5, 6 y 7: fallo. El vector queda Held.
    register_failure(f);
    if (params_.lose_frames && counters_.miss_count >= *params_.lose_frames)
    {
        LostCause c = LostCause::TargetNotFound;
        if (fail_no_image_ == counters_.miss_count) c = LostCause::NoImage;
        else if (fail_series_ == counters_.miss_count) c = LostCause::SeriesInconsistent;
        enter_lost(c);
    }
}

void TrackingMachine::unstable_step(const Frame& f)
{
    // Filas 4 y 8: con la señal activa se mantiene la causa; sin fallos; el reloj de §4.3 se detiene. SUPUESTO: el
    // holdoff «reiniciado» (§6.1) queda cargado entero, de modo que al desactivarse la señal ya está listo (fila 19).
    if (f.active)
    {
        causes_ = kSignal;
        counters_.stable_count = 0;
        counters_.holdoff_remaining = params_.post_signal_holdoff_frames;
        return;
    }

    counters_.unstable_elapsed_frames += f.clock_delta;
    const bool settling = counters_.holdoff_remaining > 0;
    // `Unstable` nunca va sin causa: sin señal activa, `Settling` cubre el holdoff y también el recuento de `settle_frames`
    // (fotogramas estables o fallos), en todo fotograma que no traiga ya una causa de imagen [Decidido, 26/12/2026].
    const std::uint8_t image = f.usable ? f.image_mask : f.maneuver_mask;
    causes_ = static_cast<std::uint8_t>(((settling || image == 0) ? kSettling : 0) | image);

    if (settling)
    {
        // Holdoff pendiente: no cuenta fallos ni estables. Solo los fotogramas entregados (Ok) lo consumen.
        // SUPUESTO: el fotograma de la desactivación (fila 19) inicia el holdoff pero no lo consume.
        if (f.ok && !f.edge) --counters_.holdoff_remaining;
    }
    else if (f.usable)
    {
        counters_.miss_count = 0;
        fail_no_image_ = fail_series_ = 0;
        if (f.image_mask != 0) counters_.stable_count = 0;                   // fila 2
        else if (++counters_.stable_count >= params_.settle_frames) { enter_tracking(f); return; }   // fila 1
    }
    else if (f.maneuver_mask != 0)
    {
        // Fila 3b: como la fila 2 (sin salto): ni fallo ni estable. El reloj ya ha avanzado.
        counters_.miss_count = 0;
        fail_no_image_ = fail_series_ = 0;
        counters_.stable_count = 0;
    }
    else
    {
        // Filas 3a, 5, 6 y 7: fallo; pone a 0 los estables.
        counters_.stable_count = 0;
        register_failure(f);
        if (params_.lose_frames && counters_.miss_count >= *params_.lose_frames)
        {
            LostCause c = LostCause::TargetNotFound;
            if (fail_no_image_ == counters_.miss_count) c = LostCause::NoImage;
            else if (fail_series_ == counters_.miss_count) c = LostCause::SeriesInconsistent;
            enter_lost(c);
            return;
        }
    }

    // §4.3, D7: agotado el tiempo de inestabilidad → Lost. SUPUESTO: si el mismo fotograma completa los estables, gana
    // Tracking (ya se ha retornado arriba).
    if (counters_.unstable_elapsed_frames >= static_cast<std::uint64_t>(params_.unstable_timeout_frames))
        enter_lost(LostCause::UnstableTimeout);
}

// ---------------------------------------------------------------------------------------------------------------------
// TRANSICIONES

void TrackingMachine::enter_tracking(const Frame& f)
{
    // Entrada (desde Searching, Lost o Unstable) o fila 1 de Tracking: el fotograma ya es Fresh.
    state_ = TrackState::Tracking;
    causes_ = 0;
    lost_cause_ = LostCause::None;
    counters_.confirm_count = counters_.miss_count = counters_.stable_count = counters_.holdoff_remaining = 0;
    counters_.unstable_elapsed_frames = 0;
    fail_no_image_ = fail_series_ = 0;

    Held h;
    h.vector.centroid_x_px = f.x;
    h.vector.centroid_y_px = f.y;
    h.vector.deviation = f.cand->deviation;
    sanitize_sky(h.vector.deviation);
    h.vector.freshness = Freshness::Fresh;
    h.vector.source_frame_index = f.index;
    held_ = std::move(h);
    fresh_now_ = true;
}

void TrackingMachine::enter_unstable(std::uint8_t causes, bool signal_active)
{
    state_ = TrackState::Unstable;
    causes_ = causes;
    lost_cause_ = LostCause::None;
    counters_.confirm_count = counters_.miss_count = counters_.stable_count = 0;
    counters_.unstable_elapsed_frames = 0;
    // Con la señal activa el holdoff queda cargado (fila 4); con una causa de imagen no hay holdoff.
    counters_.holdoff_remaining = signal_active ? params_.post_signal_holdoff_frames : 0;
    fail_no_image_ = fail_series_ = 0;
}

void TrackingMachine::enter_lost(LostCause cause)
{
    state_ = TrackState::Lost;
    causes_ = 0;
    lost_cause_ = cause;
    counters_.confirm_count = counters_.miss_count = counters_.stable_count = counters_.holdoff_remaining = 0;
    counters_.unstable_elapsed_frames = 0;
    fail_no_image_ = fail_series_ = 0;
}

void TrackingMachine::apply_reset(ResetReason)
{
    // Fila 12 y §9.1: Searching, contadores a 0, vector descartado, resets + 1. SUPUESTO: también vuelve la sesión a
    // Running (§3.2: close() y open() de nuevo reinician a Running y Searching) y se olvida el historial.
    const std::uint64_t resets = counters_.resets + 1;
    const std::uint64_t dropped = counters_.dropped;
    state_ = TrackState::Searching;
    session_ = SessionState::Running;
    causes_ = 0;
    lost_cause_ = LostCause::None;
    counters_ = Counters{};
    counters_.resets = resets;
    counters_.dropped = dropped;   // SUPUESTO: los descartados son un total de la sesión de trabajo, no de la serie
    fail_no_image_ = fail_series_ = 0;
    held_.reset();
    last_index_.reset();
    last_time_.reset();
    prev_signal_active_ = false;
    prev_centroid_.reset();
    prev_cand_index_ = 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// SALIDA

StepResult TrackingMachine::build_result(bool link_lost, InputStatus input) const
{
    StepResult r;
    r.state = state_;
    r.unstable_causes = state_ == TrackState::Unstable ? causes_ : 0;
    r.lost_cause = state_ == TrackState::Lost ? lost_cause_ : LostCause::None;
    r.session = session_;
    r.input = input;
    r.mount_link_lost = link_lost;
    r.jump_check = jump_check_;
    r.warnings = param_warnings_;
    if (jump_check_ == JumpCheck::Disabled)
        r.warnings.push_back("criterio de salto desactivado: sin escala ni umbral en píxeles");   // §4.5: nunca en silencio
    r.counters = counters_;

    if (held_)
    {
        TrackedVector v = held_->vector;
        const std::uint64_t now = last_index_.value_or(v.source_frame_index);
        v.age_frames = now > v.source_frame_index ? now - v.source_frame_index : 0;
        v.age_s.reset();
        v.stale = false;
        if (v.freshness == Freshness::Fresh)
        {
            v.age_s = 0.0;
        }
        else
        {
            // §7.1: la hora de la fuente si su calidad no es Unknown; solo con hora Unknown, el periodo configurado.
            const auto& t0 = held_->time;
            const auto& t1 = last_time_;
            const bool known = t0 && t1 && t0->utc && t1->utc && t0->quality != frame_source::TimeQuality::Unknown &&
                               t1->quality != frame_source::TimeQuality::Unknown;
            if (known)
            {
                const double s = std::chrono::duration<double>(*t1->utc - *t0->utc).count();
                if (std::isfinite(s)) v.age_s = std::max(0.0, s);
            }
            else if (params_.frame_period_s)
            {
                v.age_s = static_cast<double>(v.age_frames) * *params_.frame_period_s;
            }
            // `stale` solo si hay edad máxima configurada (requisito ROA 05/12); por defecto, siempre false. Con los dos
            // límites definidos caduca el que se supere primero (O) [Decidido, 26/12/2026]. Sin `age_s` (hora desconocida y
            // sin periodo) solo puede juzgar el de fotogramas.
            const bool by_time = params_.stale_after_s && v.age_s && *v.age_s > *params_.stale_after_s;
            const bool by_frames = params_.stale_after_frames &&
                                   v.age_frames > static_cast<std::uint64_t>(*params_.stale_after_frames);
            v.stale = by_time || by_frames;
        }
        r.vector = std::move(v);
    }
    return r;
}

}   // namespace degoras::tracking
