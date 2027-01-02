/// @file pipeline.cpp
/// Pipeline por fotograma (arquitectura.md §4). Los pasos van numerados como en «Un paso, en orden». Lo que los
/// contratos no fijan va marcado como SUPUESTO.

// C++ INCLUDES
#include <algorithm>    // std::remove_if
#include <chrono>       // std::chrono
#include <cmath>        // std::isfinite
#include <cstdio>       // std::snprintf
#include <exception>    // std::exception
#include <string>       // std::to_string

// PROJECT INCLUDES
#include "degoras/core/pipeline.hpp"

// NAMESPACES
namespace degoras::core
{

namespace
{

using result::FrameResult;

/// «AAAA-MM-DDTHH:MM:SS.mmmZ», como frame_times.csv (senales_externas.md §3.6). Sin gmtime: es portable y no usa estado
/// global. Algoritmo de días → fecha civil de Howard Hinnant.
std::string iso_utc(frame_source::TimePoint tp)
{
    using namespace std::chrono;
    const auto ms_total = duration_cast<milliseconds>(tp.time_since_epoch()).count();
    long long days = ms_total / 86400000LL;
    long long ms_day = ms_total % 86400000LL;
    if (ms_day < 0) { ms_day += 86400000LL; --days; }
    long long z = days + 719468;
    const long long era = (z >= 0 ? z : z - 146096) / 146097;
    const long long doe = z - era * 146097;
    const long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const long long y = yoe + era * 400;
    const long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const long long mp = (5 * doy + 2) / 153;
    const long long d = doy - (153 * mp + 2) / 5 + 1;
    const long long m = mp < 10 ? mp + 3 : mp - 9;
    char buf[40];
    std::snprintf(buf, sizeof buf, "%04lld-%02lld-%02lldT%02lld:%02lld:%02lld.%03lldZ", y + (m <= 2), m, d,
                  ms_day / 3600000LL, ms_day / 60000LL % 60, ms_day / 1000LL % 60, ms_day % 1000LL);
    return buf;
}

std::vector<std::string> cause_names(std::uint8_t mask)
{
    std::vector<std::string> out;
    const std::pair<tracking::UnstableCause, const char*> names[] = {
        {tracking::UnstableCause::MountSignal, "MountSignal"}, {tracking::UnstableCause::Jump, "Jump"},
        {tracking::UnstableCause::Blur, "Blur"}, {tracking::UnstableCause::GlobalChange, "GlobalChange"},
        {tracking::UnstableCause::Settling, "Settling"}};
    for (const auto& [bit, name] : names)
        if (mask & static_cast<std::uint8_t>(bit)) out.emplace_back(name);
    return out;
}

/// ¿Casa el fotograma con la serie enlazada? La fuente solo avisa en `warnings` (fuente_fotogramas.md §7) y sigue con la
/// SeriesInfo; no hay un indicador legible por máquina. SUPUESTO: se compara aquí lo constante de la serie y, si hay
/// píxeles, el tamaño real de la imagen (estados.md §9.3: ese fotograma no se usa y cuenta como fallo).
bool series_matches(const frame_source::Frame& f, const frame_source::SeriesInfo& s)
{
    if (f.series && f.series.get() != &s)
    {
        const auto& o = *f.series;
        if (o.camera_id != s.camera_id || o.width != s.width || o.height != s.height || o.roi_start_x != s.roi_start_x ||
            o.roi_start_y != s.roi_start_y || o.bin != s.bin || o.acquisition_flip != s.acquisition_flip ||
            o.colour_format != s.colour_format || o.sensor_pattern != s.sensor_pattern)
            return false;
    }
    if (f.image.width > 0 && f.image.height > 0 && s.width > 0 && s.height > 0 &&
        (f.image.width != s.width || f.image.height != s.height))
        return false;
    return true;
}

/// Avisos del estado de la calibración que acompañan a cada resultado.
void append_calibration_warnings(const calibration::BoundCalibration& bound, std::vector<std::string>& out)
{
    // «Nunca se oculta un problema en silencio» (contrato_salida.md §2): el estado de la calibración se explica en cada
    // resultado mientras no sea `Ready`. SUPUESTO: el contrato no dice cada cuánto.
    if (bound.state != calibration::CalibrationState::Ready)
        for (const auto& why : bound.reasons) out.push_back("calibración: " + why);
    for (const auto& w : bound.warnings) out.push_back("calibración: " + w);
    if (bound.state == calibration::CalibrationState::MismatchAccepted)
        out.push_back("calibración: arcsec no fiables (discrepancia aceptada)");
}

/// Copia el desvío (píxeles y cielo) al vector de salida.
void set_deviation(result::VectorOutput& out, const calibration::Deviation& d, bool unreliable)
{
    out.dx_px = d.dx_px;
    out.dy_px = d.dy_px;
    out.dAzCosEl_arcsec.reset();
    out.dEl_arcsec.reset();
    out.dAz_arcsec.reset();
    if (d.sky)
    {
        out.dAzCosEl_arcsec = d.sky->dAzCosEl_arcsec;
        out.dEl_arcsec = d.sky->dEl_arcsec;
        out.dAz_arcsec = d.sky->dAz_arcsec;
        out.daz_reason = d.sky->daz_reason;
    }
    else
    {
        out.daz_reason = calibration::DazReason::CalibrationWithheld;   // solo píxeles (contrato_salida.md §4)
    }
    out.arcsec_unreliable = unreliable && d.sky.has_value();
}

result::VectorOutput make_vector(const tracking::TrackedVector& v, bool unreliable)
{
    result::VectorOutput out;
    set_deviation(out, v.deviation, unreliable);
    out.centroid_x_px = v.centroid_x_px;
    out.centroid_y_px = v.centroid_y_px;
    out.freshness = v.freshness;
    out.source_frame_index = v.source_frame_index;
    out.age_frames = v.age_frames;
    out.age_s = v.age_s;
    out.stale = v.stale;
    return out;
}

}   // namespace

// ---------------------------------------------------------------------------------------------------------------------
// CONSTRUCCIÓN Y APERTURA

Pipeline::Pipeline(PipelineConfig config) noexcept
    : cfg_(std::move(config)), machine_(cfg_.mode, cfg_.params)
{
}

Pipeline::~Pipeline() = default;

frame_source::OpenResult Pipeline::open() noexcept
{
    try
    {
        open_warnings_.clear();
        // Mientras no se confirme la apertura, el intento cuenta como fallido: `step()` no lo repite (un `open()` explícito
        // sí, es una serie nueva).
        open_failed_ = true;
        if (!cfg_.source)
        {
            open_warnings_.push_back("pipeline: no hay fuente de fotogramas");
            return {false, "pipeline: no hay fuente de fotogramas", {}};
        }
        frame_source::OpenResult r = cfg_.source->open();
        opened_ = false;
        for (const auto& w : r.warnings) open_warnings_.push_back("fuente: " + w);
        if (!r.ok)
        {
            open_warnings_.push_back("fuente: no se pudo abrir: " + r.message);
            return r;
        }
        series_ = cfg_.source->series_info();
        if (!series_)
        {
            open_warnings_.push_back("fuente: abierta sin SeriesInfo");
            return {false, "la fuente se abrió pero no da SeriesInfo", r.warnings};
        }
        // Paso 2: la calibración se enlaza con la serie al abrirla (calibracion.md §11).
        bound_ = calibration::bind(cfg_.calibration, *series_, cfg_.bind_options);
        // Una serie nueva hace incomparables los píxeles: reinicio (estados.md §9.1). La primera apertura no lo es.
        if (ever_opened_) pending_reset_ = tracking::ResetReason::NewSeries;
        ever_opened_ = true;
        opened_ = true;
        open_failed_ = false;
        failed_ = false;
        last_mount_ = {};
        last_laser_ = tracking::LaserFiringStatus::NotConfigured;
        if (cfg_.mount) cfg_.mount->reset();
        if (cfg_.laser) cfg_.laser->reset();
        reset_detectors();   // en toda apertura, también la primera: un detector puede llegar ya usado
        return r;
    }
    catch (...)
    {
        opened_ = false;
        open_failed_ = true;
        return {false, "excepción interna al abrir la serie", {}};
    }
}

void Pipeline::request_stop() noexcept
{
    if (cfg_.source) cfg_.source->request_stop();
}

void Pipeline::request_reset(tracking::ResetReason reason) noexcept
{
    pending_reset_ = reason;
    detectors_reset_pending_ = true;   // se atiende en el paso: aquí no se toca ningún detector
}

void Pipeline::reset_detectors() noexcept
{
    if (cfg_.detector) cfg_.detector->reset();
    if (cfg_.beam_detector) cfg_.beam_detector->reset();
    detectors_reset_pending_ = false;
}

void Pipeline::set_bind_options(const calibration::BindOptions& options) noexcept
{
    try
    {
        // Un `reduction_k` distinto cambia la geometría de los píxeles (estados.md §9.2): no se puede aplicar en caliente.
        if (options.reduction_k != cfg_.bind_options.reduction_k)
            notices_.push_back("calibración: reduction_k distinto (" + std::to_string(cfg_.bind_options.reduction_k) +
                               " → " + std::to_string(options.reduction_k) + "): requiere reinicio de la serie");
        cfg_.bind_options = options;
        if (!opened_ || !series_) return;
        bound_ = calibration::bind(cfg_.calibration, *series_, options);
        const bool have_vector = last_ && last_->vector;
        std::optional<calibration::Deviation> dev;
        if (have_vector)
        {
            dev = calibration::to_deviation(bound_, last_->vector->centroid_x_px, last_->vector->centroid_y_px,
                                            cfg_.elevation, options);
            // §9.2: el llamante (aquí, el pipeline) recalcula el desvío del vector retenido desde su centroide.
            machine_.rebind(*dev);
        }
        // El último resultado es la base del de fallo (`failure_result`): se pone al día con la vinculación nueva para no
        // publicar una referencia o un desvío de la anterior.
        if (last_)
        {
            last_->calibration_state = bound_.state;
            last_->calibration_provisional = bound_.provisional;
            last_->reference.name = bound_.reference_name;
            last_->reference.requested_name = bound_.reference_requested;
            last_->reference.status = bound_.reference_status;
            last_->reference.origin = bound_.reference_origin;
            last_->reference.x_px = bound_.ref_x_px;
            last_->reference.y_px = bound_.ref_y_px;
            const auto stale_text = [](const std::string& w)
            { return w.rfind("calibración:", 0) == 0 || w.rfind("desvío lejos del centro", 0) == 0; };
            last_->warnings.erase(std::remove_if(last_->warnings.begin(), last_->warnings.end(), stale_text),
                                  last_->warnings.end());
            append_calibration_warnings(bound_, last_->warnings);
            if (have_vector)
            {
                set_deviation(*last_->vector, *dev, bound_.state == calibration::CalibrationState::MismatchAccepted);
                result::mark_far_from_center(*last_->vector, last_->warnings, *dev, cfg_.far_from_center_threshold_arcsec);
            }
        }
    }
    catch (...) {}
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO

FrameResult Pipeline::step() noexcept
{
    try
    {
        return step_impl();
    }
    catch (const std::exception& e)
    {
        failed_ = true;
        try { return failure_result(std::string("excepción interna: ") + e.what()); } catch (...) { return FrameResult{}; }
    }
    catch (...)
    {
        failed_ = true;
        try { return failure_result("excepción interna desconocida"); } catch (...) { return FrameResult{}; }
    }
}

/// Resultado cuando una excepción escapó de lo que el pipeline no controla: sesión `Failed` y el último estado
/// conservado (arquitectura.md §7: «el catch publica un resultado con session = Failed»).
FrameResult Pipeline::failure_result(const std::string& message)
{
    FrameResult r = last_ ? *last_ : FrameResult{};
    r.session_state = tracking::SessionState::Failed;
    r.input_status = tracking::InputStatus::Failed;
    r.transition.reset();
    r.warnings.push_back(message);
    return r;
}

FrameResult Pipeline::step_impl()
{
    using Clock = std::chrono::steady_clock;
    const auto t_begin = Clock::now();
    last_frame_.reset();
    timing_ = StepTiming{};
    if (failed_) return failure_result("pipeline detenido tras un error interno");

    // Apertura perezosa (SUPUESTO). Si falla, se alimenta a la máquina con un `Fatal`: sesión `Failed`, estado conservado.
    // Si `open()` ya se intentó y falló (p. ej. lo hizo `Session::run`), no se vuelve a llamar a `source->open()`: se
    // publica el `Fatal` con los avisos guardados.
    bool open_failed = false;
    if (!opened_)
    {
        if (!open_failed_) open();
        open_failed = !opened_;
    }

    // Paso 1: lectura.
    frame_source::ReadResult rr;
    if (open_failed) rr.status = frame_source::ReadStatus::Fatal;
    else rr = cfg_.source->read(cfg_.read_timeout);
    const auto t_read = Clock::now();

    // Un `Ok` sin fotograma no debería ocurrir; se trata como `Corrupt` (SUPUESTO).
    std::vector<std::string> warnings;
    if (rr.status == frame_source::ReadStatus::Ok && !rr.frame)
    {
        rr.status = frame_source::ReadStatus::Corrupt;
        warnings.push_back("fuente: lectura Ok sin fotograma; se trata como Corrupt");
    }
    const bool ok = rr.status == frame_source::ReadStatus::Ok;
    const bool has_index = ok || rr.status == frame_source::ReadStatus::Corrupt;
    // SUPUESTO: Timeout, EndOfSource y Fatal no llevan un índice fiable; se repite el último para no inventar huecos.
    const std::uint64_t index = has_index ? rr.index : last_index_;
    const frame_source::Frame* frame = ok ? rr.frame.get() : nullptr;
    if (ok) last_frame_ = rr.frame;

    for (const auto& w : open_warnings_) warnings.push_back(w);
    open_warnings_.clear();
    for (auto& w : notices_) warnings.push_back(std::move(w));
    notices_.clear();
    if (!rr.message.empty() && !ok) warnings.push_back("fuente: " + rr.message);
    for (const auto& w : rr.warnings) warnings.push_back("fuente: " + w);

    // Calibración: lo que no sea `Ready` o `MismatchAccepted` no da escala (solo píxeles).
    std::optional<double> scale;
    if (bound_.model && std::isfinite(bound_.model->arcsecPerPixel) && bound_.model->arcsecPerPixel > 0.0)
        scale = bound_.model->arcsecPerPixel;

    // Reinicio pedido: los detectores olvidan antes de ver este fotograma, que la máquina ya procesa como serie nueva
    // (estados.md §8, fila 12).
    if (detectors_reset_pending_) reset_detectors();

    // Paso 3 y 4: detección. Se calcula siempre que haya fotograma utilizable, también con la señal activa (estados.md
    // §6.1: «la detección se sigue calculando»); la máquina decide si cuenta.
    const bool series_bad = frame && series_ && !series_matches(*frame, *series_);
    if (series_bad) warnings.push_back("fotograma incoherente con la serie (cámara, tamaño, recorte, volteo o formato)");
    DetectionOutcome det;
    std::optional<BeamDetection> beam;
    if (frame && !series_bad)
    {
        if (!cfg_.detector)
        {
            warnings.push_back("no hay detector configurado");
        }
        else
        {
            try
            {
                det = cfg_.detector->detect(*frame, ModeContext{cfg_.mode});
            }
            catch (const std::exception& e)
            {
                det = DetectionOutcome{};
                warnings.push_back(std::string("detector: excepción: ") + e.what());
            }
            catch (...)
            {
                det = DetectionOutcome{};
                warnings.push_back("detector: excepción desconocida");
            }
        }
        if (det.found && !(std::isfinite(det.x_px) && std::isfinite(det.y_px)))
        {
            det.found = false;
            warnings.push_back("detector: centroide no finito, se trata como sin candidata");
        }

        // Haz secundario. Con `beam_detector` manda él, aunque no vea nada o falle: mezclar dos fuentes haría saltar la
        // punta de una a otra. Sin él, vale lo que dé el detector del objetivo. Su barrera es propia: un fallo no toca
        // `det`. En modo haz no se ejecuta: el objetivo ya es el haz, y medirlo dos veces daría salidas contradictorias.
        if (cfg_.beam_detector && cfg_.mode != tracking::Mode::Beam)
        {
            try
            {
                beam = cfg_.beam_detector->detect(*frame, ModeContext{cfg_.mode});
            }
            catch (const std::exception& e)
            {
                warnings.push_back(std::string("detector de haz: excepción: ") + e.what());
            }
            catch (...)
            {
                warnings.push_back("detector de haz: excepción desconocida");
            }
            if (beam && !(std::isfinite(beam->tip_x_px) && std::isfinite(beam->tip_y_px)))
            {
                beam.reset();
                warnings.push_back("detector de haz: punta no finita, se trata como haz no visto");
            }
        }
        else if (det.beam && std::isfinite(det.beam->tip_x_px) && std::isfinite(det.beam->tip_y_px))
        {
            beam = det.beam;
        }
    }

    // Paso 2: señales externas. Sin hora (Corrupt, Timeout), la señal usa su último valor (senales_externas.md §3.4).
    const frame_source::FrameTime time = frame ? frame->time : frame_source::FrameTime{};
    const bool read_signals = ok || rr.status == frame_source::ReadStatus::Corrupt || rr.status == frame_source::ReadStatus::Timeout;
    if (read_signals)
    {
        last_mount_ = cfg_.mount ? cfg_.mount->read(time, index) : mount_signal::MountReading{};
        last_laser_ = cfg_.laser ? cfg_.laser->read(time, index) : tracking::LaserFiringStatus::NotConfigured;
    }

    // Paso 5 y 6: StepInput con el desvío ya calculado por `calibration` (la máquina no convierte).
    tracking::StepInput in;
    in.read = rr.status;
    in.index = index;
    in.series_inconsistent = series_bad;
    in.mount = last_mount_.status;
    in.mount_link_lost = last_mount_.link_lost;
    in.scale_arcsec_per_px = scale;
    in.calibration = bound_.state;
    in.reset = pending_reset_;
    pending_reset_.reset();
    if (frame) in.time = frame->time;
    if (det.found)
    {
        in.candidate = tracking::Candidate{
            det.x_px, det.y_px,
            calibration::to_deviation(bound_, det.x_px, det.y_px, cfg_.elevation, cfg_.bind_options)};
    }
    // También sin candidata: un detector que ve una maniobra no da posición. Qué hacer con ellos lo decide la máquina,
    // que también los usa sin candidata: fila 3b, no es un fallo (estados.md §8, filas 2 y 3b, D18).
    in.blur_flag = det.blur;
    in.global_change_flag = det.global_change;
    const tracking::StepResult sr = machine_.step(in);
    if (has_index) last_index_ = index;

    // Paso 7: FrameResult.
    FrameResult r;
    r.camera_id = series_ ? series_->camera_id : std::string{};
    r.mode = cfg_.mode;
    r.frame_index = index;
    if (frame && frame->time.quality != frame_source::TimeQuality::Unknown && frame->time.utc)
    {
        r.timestamp_utc = iso_utc(*frame->time.utc);
        r.time_quality = frame->time.quality;
    }
    r.session_state = sr.session;
    r.input_status = sr.input;
    r.track_state = sr.state;
    r.unstable_causes_mask = sr.unstable_causes;
    r.unstable_causes = cause_names(sr.unstable_causes);
    r.lost_cause = sr.lost_cause;
    r.mount_signal = last_mount_.status;
    r.mount_link_lost = sr.mount_link_lost;
    r.laser_firing = last_laser_;
    r.counters = sr.counters;
    r.transition = sr.transition;

    r.calibration_state = bound_.state;
    r.calibration_provisional = bound_.provisional;
    r.reference.name = bound_.reference_name;
    r.reference.requested_name = bound_.reference_requested;
    r.reference.status = bound_.reference_status;
    r.reference.origin = bound_.reference_origin;
    r.reference.x_px = bound_.ref_x_px;
    r.reference.y_px = bound_.ref_y_px;
    // SUPUESTO: `BoundCalibration` no expone el radio del diafragma, así que `reference.radius_px` queda vacío.

    r.jump_check = sr.jump_check;
    r.warnings = sr.warnings;
    for (auto& w : warnings) r.warnings.push_back(std::move(w));
    append_calibration_warnings(bound_, r.warnings);

    if (sr.vector)
    {
        r.vector = make_vector(*sr.vector, bound_.state == calibration::CalibrationState::MismatchAccepted);
        result::mark_far_from_center(*r.vector, r.warnings, sr.vector->deviation, cfg_.far_from_center_threshold_arcsec);
    }

    // Opcionales: solo con una detección de este fotograma.
    if (det.found && (det.fwhm_px || det.peak_adu || det.saturated))
    {
        result::TargetMetrics tm;
        tm.fwhm_px = det.fwhm_px;
        if (det.fwhm_px && scale) tm.fwhm_arcsec = *det.fwhm_px * *scale;
        tm.peak_adu = det.peak_adu;
        tm.saturated = det.saturated;
        r.target_metrics = tm;
    }
    r.stars = det.stars;

    // Haz láser (contrato_salida.md §2, notas de laser_beam). Fuera de la máquina de estados: nunca cambia el estado.
    result::LaserBeamOutput& lb = r.laser_beam;
    lb.aim_offset_arcsec = cfg_.aim_offset;
    if (frame && !series_bad)
    {
        // Posición del objeto: la del mismo fotograma si existe; si no, la del último vector retenido (§2).
        std::optional<std::pair<double, double>> object;
        if (det.found) object = std::make_pair(det.x_px, det.y_px);
        else if (sr.vector) object = std::make_pair(sr.vector->centroid_x_px, sr.vector->centroid_y_px);

        std::optional<std::pair<double, double>> aim;
        bool no_calibration = false;
        if (object)
        {
            const bool zero = cfg_.aim_offset.daz_cos_el == 0.0 && cfg_.aim_offset.del == 0.0;
            if (zero) aim = object;
            else if (const auto d = calibration::sky_to_px(bound_, cfg_.aim_offset.daz_cos_el, cfg_.aim_offset.del))
                aim = std::make_pair(object->first + d->first, object->second + d->second);
            else no_calibration = true;
        }
        if (aim)
        {
            lb.aim_x_px = aim->first;
            lb.aim_y_px = aim->second;
        }
        if (beam)
        {
            lb.beam_seen = true;
            lb.tip_x_px = beam->tip_x_px;
            lb.tip_y_px = beam->tip_y_px;
            if (!object) lb.correction_reason = result::CorrectionReason::NoTarget;
            else if (no_calibration) lb.correction_reason = result::CorrectionReason::NoCalibration;
            else
            {
                lb.correction = calibration::deviation_between(bound_, beam->tip_x_px, beam->tip_y_px, aim->first,
                                                               aim->second, cfg_.elevation, cfg_.bind_options, "aim_point");
                lb.correction_reason = result::CorrectionReason::None;
            }
        }
    }

    last_ = r;
    const auto t_end = Clock::now();
    timing_.read_ms = std::chrono::duration<double, std::milli>(t_read - t_begin).count();
    timing_.process_ms = std::chrono::duration<double, std::milli>(t_end - t_read).count();
    return r;
}

}   // namespace degoras::core
