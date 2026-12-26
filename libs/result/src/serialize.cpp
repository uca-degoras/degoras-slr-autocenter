// Serialización de FrameResult a JSON (docs/diseno/contrato_salida.md §3).
// to_json no lanza: lleva una barrera try/catch (D12).

// C++ INCLUDES
#include <cmath>        // std::isfinite
#include <optional>     // std::optional
#include <string>       // std::string
#include <string_view>  // std::string_view
#include <utility>      // std::move
#include <vector>       // std::vector

// THIRD PARTY INCLUDES
#include <nlohmann/json.hpp>

// PROJECT INCLUDES
#include "degoras/result/serialize.hpp"

// NAMESPACES
namespace degoras::result
{

namespace
{

// ordered_json conserva el orden de las claves del contrato (el ejemplo de §4 las da en ese orden).
using ojson = nlohmann::ordered_json;

namespace cal = degoras::calibration;
namespace trk = degoras::tracking;

constexpr const char* kFallback = "{\"error\":\"serialization_failed\"}";

std::string join(std::string_view prefix, std::string_view key)
{
    std::string s(prefix);
    if (!s.empty())
        s += '.';
    s += key;
    return s;
}

/// Reúne los avisos que genera la propia serialización (valores no finitos, enumerados sin texto). Se añaden al
/// final de `warnings` (§3).
class Writer
{
public:
    std::vector<std::string> notes;

    /// Un double: NaN o infinito -> null y un aviso con la ruta del campo (§3).
    ojson number(double v, const std::string& path)
    {
        if (std::isfinite(v))
            return v;
        notes.push_back("valor no finito en '" + path + "': se publica null");
        return nullptr;
    }

    ojson number(const std::optional<double>& v, const std::string& path)
    {
        return v ? number(*v, path) : ojson(nullptr);
    }

    /// Texto de un enumerado. nullptr = el valor no tiene texto (fuera de rango) y sale null con aviso.
    ojson text(const char* s, const std::string& path)
    {
        if (s != nullptr)
            return s;
        notes.push_back("valor de enumerado fuera de rango en '" + path + "': se publica null");
        return nullptr;
    }

    /// Enumerado de `calibration` que existe en el código pero no en el contrato de salida: null con aviso.
    ojson not_in_contract(const char* name, const std::string& path)
    {
        notes.push_back("'" + path + "': el valor " + name + " no figura en el contrato de salida; se publica null");
        return nullptr;
    }
};

// ---------------------------------------------------------------------------------------------------------------------
// TEXTO DE LOS ENUMERADOS: el identificador de C++ (§3)

const char* name_of(trk::TrackState v)
{
    switch (v)
    {
        case trk::TrackState::Searching: return "Searching";
        case trk::TrackState::Tracking: return "Tracking";
        case trk::TrackState::Unstable: return "Unstable";
        case trk::TrackState::Lost: return "Lost";
    }
    return nullptr;
}

const char* name_of(trk::SessionState v)
{
    switch (v)
    {
        case trk::SessionState::Running: return "Running";
        case trk::SessionState::Finished: return "Finished";
        case trk::SessionState::Failed: return "Failed";
    }
    return nullptr;
}

const char* name_of(trk::Mode v)
{
    switch (v)
    {
        case trk::Mode::Stars: return "Stars";
        case trk::Mode::Satellite: return "Satellite";
        case trk::Mode::Beam: return "Beam";
    }
    return nullptr;
}

const char* name_of(trk::MountSignalStatus v)
{
    switch (v)
    {
        case trk::MountSignalStatus::NotConfigured: return "NotConfigured";
        case trk::MountSignalStatus::Inactive: return "Inactive";
        case trk::MountSignalStatus::Active: return "Active";
    }
    return nullptr;
}

const char* name_of(trk::LaserFiringStatus v)
{
    switch (v)
    {
        case trk::LaserFiringStatus::NotConfigured: return "NotConfigured";
        case trk::LaserFiringStatus::Inactive: return "Inactive";
        case trk::LaserFiringStatus::Active: return "Active";
    }
    return nullptr;
}

const char* name_of(trk::Freshness v)
{
    switch (v)
    {
        case trk::Freshness::Fresh: return "Fresh";
        case trk::Freshness::Held: return "Held";
    }
    return nullptr;
}

const char* name_of(trk::InputStatus v)
{
    switch (v)
    {
        case trk::InputStatus::Ok: return "Ok";
        case trk::InputStatus::NoImage: return "NoImage";
        case trk::InputStatus::Finished: return "Finished";
        case trk::InputStatus::Failed: return "Failed";
    }
    return nullptr;
}

const char* name_of(trk::LostCause v)
{
    switch (v)
    {
        case trk::LostCause::None: return "None";
        case trk::LostCause::TargetNotFound: return "TargetNotFound";
        case trk::LostCause::NoImage: return "NoImage";
        case trk::LostCause::SeriesInconsistent: return "SeriesInconsistent";
        case trk::LostCause::UnstableTimeout: return "UnstableTimeout";
    }
    return nullptr;
}

const char* name_of(trk::JumpCheck v)
{
    switch (v)
    {
        case trk::JumpCheck::ArcsecScale: return "ArcsecScale";
        case trk::JumpCheck::PixelThreshold: return "PixelThreshold";
        case trk::JumpCheck::Disabled: return "Disabled";
    }
    return nullptr;
}

const char* name_of(trk::ResetReason v)
{
    switch (v)
    {
        case trk::ResetReason::NewSeries: return "NewSeries";
        case trk::ResetReason::ModeChange: return "ModeChange";
        case trk::ResetReason::GeometryChange: return "GeometryChange";
        case trk::ResetReason::Operator: return "Operator";
    }
    return nullptr;
}

const char* name_of(frame_source::TimeQuality v)
{
    switch (v)
    {
        case frame_source::TimeQuality::Measured: return "Measured";
        case frame_source::TimeQuality::Estimated: return "Estimated";
        case frame_source::TimeQuality::Unknown: return "Unknown";
    }
    return nullptr;
}

const char* name_of(CorrectionReason v)
{
    switch (v)
    {
        case CorrectionReason::None: return "None";
        case CorrectionReason::NoBeam: return "NoBeam";
        case CorrectionReason::NoTarget: return "NoTarget";
        case CorrectionReason::NoCalibration: return "NoCalibration";
    }
    return nullptr;
}

const char* name_of(cal::ParamStatus v)
{
    switch (v)
    {
        case cal::ParamStatus::Confirmed: return "Confirmed";
        case cal::ParamStatus::Measured: return "Measured";
        case cal::ParamStatus::Assumed: return "Assumed";
        case cal::ParamStatus::Pending: return "Pending";
        case cal::ParamStatus::Unknown: return "Unknown";
    }
    return nullptr;
}

const char* name_of(cal::ReferenceOrigin v)
{
    switch (v)
    {
        case cal::ReferenceOrigin::Json: return "Json";
        case cal::ReferenceOrigin::Session: return "Session";
        case cal::ReferenceOrigin::Manual: return "Manual";
        case cal::ReferenceOrigin::Derived: return "Derived";
    }
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------------------
// ENUMERADOS DE `calibration` CON ENUMERADORES QUE EL CONTRATO NO TIENE

/// Estados del contrato: Ready, Missing, Mismatch, MismatchAccepted y ReferenceUnusable. InvalidOptions existe en
/// bind.hpp y no en el contrato: sale null con aviso hasta que se confirme qué publicar (SUPUESTO).
ojson calibration_state_json(Writer& w, cal::CalibrationState v, const std::string& path)
{
    switch (v)
    {
        case cal::CalibrationState::Ready: return "Ready";
        case cal::CalibrationState::Missing: return "Missing";
        case cal::CalibrationState::Mismatch: return "Mismatch";
        case cal::CalibrationState::MismatchAccepted: return "MismatchAccepted";
        case cal::CalibrationState::ReferenceUnusable: return "ReferenceUnusable";
        case cal::CalibrationState::InvalidOptions: return w.not_in_contract("InvalidOptions", path);
    }
    return w.text(nullptr, path);
}

/// Motivos del contrato: None, ElevationUnavailable, NearZenith y CalibrationWithheld. InvalidInput existe en bind.hpp
/// y no en el contrato: sale null con aviso (SUPUESTO).
ojson daz_reason_json(Writer& w, cal::DazReason v, const std::string& path)
{
    switch (v)
    {
        case cal::DazReason::None: return "None";
        case cal::DazReason::ElevationUnavailable: return "ElevationUnavailable";
        case cal::DazReason::NearZenith: return "NearZenith";
        case cal::DazReason::CalibrationWithheld: return "CalibrationWithheld";
        case cal::DazReason::InvalidInput: return w.not_in_contract("InvalidInput", path);
    }
    return w.text(nullptr, path);
}

// ---------------------------------------------------------------------------------------------------------------------
// BLOQUES

ojson counters_json(Writer& w, const trk::Counters& c, const std::string& path)
{
    (void)w;
    (void)path;
    ojson j = ojson::object();
    j["confirm_count"] = c.confirm_count;
    j["miss_count"] = c.miss_count;
    j["stable_count"] = c.stable_count;
    j["holdoff_remaining"] = c.holdoff_remaining;
    j["unstable_elapsed_frames"] = c.unstable_elapsed_frames;
    j["dropped"] = c.dropped;
    j["resets"] = c.resets;
    return j;
}

/// SUPUESTO: el contrato solo muestra `transition: null`; las claves de una transición real son las de
/// estados.md §11 (`Transition`) en snake_case.
ojson transition_json(Writer& w, const std::optional<trk::Transition>& t, const std::string& path)
{
    if (!t)
        return nullptr;
    ojson j = ojson::object();
    j["from"] = w.text(name_of(t->from), join(path, "from"));
    j["to"] = w.text(name_of(t->to), join(path, "to"));
    j["unstable_causes_mask"] = static_cast<unsigned>(t->unstable_causes);
    j["lost_cause"] = w.text(name_of(t->lost_cause), join(path, "lost_cause"));
    j["reset"] = t->reset ? w.text(name_of(*t->reset), join(path, "reset")) : ojson(nullptr);
    return j;
}

ojson reference_json(Writer& w, const ReferenceOutput& r, const std::string& path)
{
    ojson j = ojson::object();
    j["name"] = r.name;
    j["requested_name"] = r.requested_name ? ojson(*r.requested_name) : ojson(nullptr);
    j["status"] = w.text(name_of(r.status), join(path, "status"));
    j["origin"] = w.text(name_of(r.origin), join(path, "origin"));
    j["x_px"] = w.number(r.x_px, join(path, "x_px"));
    j["y_px"] = w.number(r.y_px, join(path, "y_px"));
    j["radius_px"] = w.number(r.radius_px, join(path, "radius_px"));
    return j;
}

ojson vector_json(Writer& w, const VectorOutput& v, const std::string& path)
{
    ojson j = ojson::object();
    j["dx_px"] = w.number(v.dx_px, join(path, "dx_px"));
    j["dy_px"] = w.number(v.dy_px, join(path, "dy_px"));
    j["centroid_x_px"] = w.number(v.centroid_x_px, join(path, "centroid_x_px"));
    j["centroid_y_px"] = w.number(v.centroid_y_px, join(path, "centroid_y_px"));
    j["dAzCosEl_arcsec"] = w.number(v.dAzCosEl_arcsec, join(path, "dAzCosEl_arcsec"));
    j["dEl_arcsec"] = w.number(v.dEl_arcsec, join(path, "dEl_arcsec"));
    j["dAz_arcsec"] = w.number(v.dAz_arcsec, join(path, "dAz_arcsec"));
    j["daz_reason"] = daz_reason_json(w, v.daz_reason, join(path, "daz_reason"));
    j["arcsec_unreliable"] = v.arcsec_unreliable;
    j["freshness"] = w.text(name_of(v.freshness), join(path, "freshness"));
    j["source_frame_index"] = v.source_frame_index;
    j["age_frames"] = v.age_frames;
    j["age_s"] = w.number(v.age_s, join(path, "age_s"));
    j["stale"] = v.stale;
    j["far_from_center"] = v.far_from_center;
    return j;
}

/// La corrección del haz lleva las mismas claves de desvío que `vector`; `reference_used` no se serializa porque es
/// siempre el punto de apuntado (§3). Sin `sky` los arcsec van a null y el motivo es CalibrationWithheld (§4).
ojson correction_json(Writer& w, const cal::Deviation& d, const std::string& path)
{
    ojson j = ojson::object();
    j["dx_px"] = w.number(d.dx_px, join(path, "dx_px"));
    j["dy_px"] = w.number(d.dy_px, join(path, "dy_px"));
    if (d.sky)
    {
        j["dAzCosEl_arcsec"] = w.number(d.sky->dAzCosEl_arcsec, join(path, "dAzCosEl_arcsec"));
        j["dEl_arcsec"] = w.number(d.sky->dEl_arcsec, join(path, "dEl_arcsec"));
        j["dAz_arcsec"] = w.number(d.sky->dAz_arcsec, join(path, "dAz_arcsec"));
        j["daz_reason"] = daz_reason_json(w, d.sky->daz_reason, join(path, "daz_reason"));
    }
    else
    {
        j["dAzCosEl_arcsec"] = nullptr;
        j["dEl_arcsec"] = nullptr;
        j["dAz_arcsec"] = nullptr;
        j["daz_reason"] = "CalibrationWithheld";
    }
    return j;
}

ojson target_metrics_json(Writer& w, const std::optional<TargetMetrics>& m, const std::string& path)
{
    if (!m)
        return nullptr;
    ojson j = ojson::object();
    j["fwhm_px"] = w.number(m->fwhm_px, join(path, "fwhm_px"));
    j["fwhm_arcsec"] = w.number(m->fwhm_arcsec, join(path, "fwhm_arcsec"));
    j["peak_adu"] = w.number(m->peak_adu, join(path, "peak_adu"));
    j["saturated"] = m->saturated;
    return j;
}

ojson laser_beam_json(Writer& w, const LaserBeamOutput& b, const std::string& path)
{
    ojson j = ojson::object();
    j["beam_seen"] = b.beam_seen;
    j["tip_x_px"] = w.number(b.tip_x_px, join(path, "tip_x_px"));
    j["tip_y_px"] = w.number(b.tip_y_px, join(path, "tip_y_px"));
    j["aim_x_px"] = w.number(b.aim_x_px, join(path, "aim_x_px"));
    j["aim_y_px"] = w.number(b.aim_y_px, join(path, "aim_y_px"));
    ojson offset = ojson::object();
    offset["daz_cos_el"] = w.number(b.aim_offset_arcsec.daz_cos_el, join(path, "aim_offset_arcsec.daz_cos_el"));
    offset["del"] = w.number(b.aim_offset_arcsec.del, join(path, "aim_offset_arcsec.del"));
    j["aim_offset_arcsec"] = std::move(offset);
    j["correction"] = b.correction ? correction_json(w, *b.correction, join(path, "correction")) : ojson(nullptr);
    j["correction_reason"] = w.text(name_of(b.correction_reason), join(path, "correction_reason"));
    return j;
}

ojson stars_json(Writer& w, const std::vector<StarDetection>& stars)
{
    ojson arr = ojson::array();
    for (std::size_t i = 0; i < stars.size(); ++i)
    {
        const std::string path = "stars[" + std::to_string(i) + "]";
        ojson s = ojson::object();
        s["x_px"] = w.number(stars[i].x_px, join(path, "x_px"));
        s["y_px"] = w.number(stars[i].y_px, join(path, "y_px"));
        s["fwhm_px"] = w.number(stars[i].fwhm_px, join(path, "fwhm_px"));
        arr.push_back(std::move(s));
    }
    return arr;
}

ojson build(Writer& w, const FrameResult& r)
{
    ojson j = ojson::object();
    j["camera_id"] = r.camera_id;
    j["mode"] = w.text(name_of(r.mode), "mode");
    j["frame_index"] = r.frame_index;
    j["timestamp_utc"] = r.timestamp_utc ? ojson(*r.timestamp_utc) : ojson(nullptr);
    j["time_quality"] = w.text(name_of(r.time_quality), "time_quality");
    j["session_state"] = w.text(name_of(r.session_state), "session_state");
    j["input_status"] = w.text(name_of(r.input_status), "input_status");
    j["track_state"] = w.text(name_of(r.track_state), "track_state");
    j["unstable_causes_mask"] = static_cast<unsigned>(r.unstable_causes_mask);
    j["unstable_causes"] = r.unstable_causes;
    j["lost_cause"] = w.text(name_of(r.lost_cause), "lost_cause");
    j["mount_signal"] = w.text(name_of(r.mount_signal), "mount_signal");
    j["mount_link_lost"] = r.mount_link_lost;
    j["laser_firing"] = w.text(name_of(r.laser_firing), "laser_firing");
    j["counters"] = counters_json(w, r.counters, "counters");
    j["transition"] = transition_json(w, r.transition, "transition");
    j["calibration_state"] = calibration_state_json(w, r.calibration_state, "calibration_state");
    j["calibration_provisional"] = r.calibration_provisional;
    j["reference"] = reference_json(w, r.reference, "reference");
    j["vector"] = r.vector ? vector_json(w, *r.vector, "vector") : ojson(nullptr);
    j["target_metrics"] = target_metrics_json(w, r.target_metrics, "target_metrics");
    j["laser_beam"] = laser_beam_json(w, r.laser_beam, "laser_beam");
    j["stars"] = stars_json(w, r.stars);
    j["jump_check"] = w.text(name_of(r.jump_check), "jump_check");

    // Los avisos del resultado, y detrás los de la propia serialización.
    ojson warnings = ojson::array();
    for (const auto& s : r.warnings)
        warnings.push_back(s);
    for (const auto& s : w.notes)
        warnings.push_back(s);
    j["warnings"] = std::move(warnings);
    return j;
}

}   // namespace

std::string to_json(const FrameResult& result, int indent) noexcept
{
    try
    {
        Writer w;
        const ojson j = build(w, result);
        // error_handler_t::replace: un texto que no sea UTF-8 válido (un aviso, un camera_id) no hace lanzar a dump().
        return j.dump(indent, ' ', false, ojson::error_handler_t::replace);
    }
    catch (...)
    {
        try
        {
            return kFallback;
        }
        catch (...)
        {
            return {};
        }
    }
}

}   // namespace degoras::result
