#include "dump.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <vector>


namespace degoras::cli
{

std::string quote(const std::string& text)
{
    std::string out = "\"";
    for (const char c : text)
    {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (static_cast<unsigned char>(c) < 0x20)
        {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\u%04x", c);
            out += buf;
        }
        else out += c;
    }
    return out + '"';
}

std::string number(double value)
{
    if (!std::isfinite(value)) return {};
    char buf[64];
    const auto res = std::to_chars(buf, buf + sizeof buf, value);
    return std::string(buf, res.ptr);
}

const char* name(tracking::Mode v)
{
    switch (v)
    {
        case tracking::Mode::Stars: return "Stars";
        case tracking::Mode::Satellite: return "Satellite";
        case tracking::Mode::Beam: return "Beam";
    }
    return "Unknown";
}

#define NAME_CASE(E, X) case E::X: return #X;

const char* name(calibration::CalibrationState v)
{
    using E = calibration::CalibrationState;
    switch (v)
    {
        NAME_CASE(E, Ready) NAME_CASE(E, Missing) NAME_CASE(E, Mismatch) NAME_CASE(E, MismatchAccepted)
        NAME_CASE(E, ReferenceUnusable) NAME_CASE(E, InvalidOptions)
    }
    return "Unknown";
}

namespace
{

#define SIMPLE_NAME(TYPE, ...)            \
    const char* name(TYPE v)              \
    {                                     \
        using E = TYPE;                   \
        switch (v)                        \
        {                                 \
            __VA_ARGS__                   \
            default: return "Unknown";    \
        }                                 \
    }

SIMPLE_NAME(tracking::SessionState, NAME_CASE(E, Running) NAME_CASE(E, Finished) NAME_CASE(E, Failed))
SIMPLE_NAME(tracking::InputStatus, NAME_CASE(E, Ok) NAME_CASE(E, NoImage) NAME_CASE(E, Finished) NAME_CASE(E, Failed))
SIMPLE_NAME(tracking::TrackState, NAME_CASE(E, Searching) NAME_CASE(E, Tracking) NAME_CASE(E, Unstable) NAME_CASE(E, Lost))
SIMPLE_NAME(tracking::LostCause, NAME_CASE(E, None) NAME_CASE(E, TargetNotFound) NAME_CASE(E, NoImage)
            NAME_CASE(E, SeriesInconsistent) NAME_CASE(E, UnstableTimeout))
SIMPLE_NAME(tracking::MountSignalStatus, NAME_CASE(E, NotConfigured) NAME_CASE(E, Inactive) NAME_CASE(E, Active))
SIMPLE_NAME(tracking::LaserFiringStatus, NAME_CASE(E, NotConfigured) NAME_CASE(E, Inactive) NAME_CASE(E, Active))
SIMPLE_NAME(tracking::JumpCheck, NAME_CASE(E, ArcsecScale) NAME_CASE(E, PixelThreshold) NAME_CASE(E, Disabled))
SIMPLE_NAME(tracking::Freshness, NAME_CASE(E, Fresh) NAME_CASE(E, Held))
SIMPLE_NAME(frame_source::TimeQuality, NAME_CASE(E, Measured) NAME_CASE(E, Estimated) NAME_CASE(E, Unknown))
SIMPLE_NAME(calibration::DazReason, NAME_CASE(E, None) NAME_CASE(E, ElevationUnavailable) NAME_CASE(E, NearZenith)
            NAME_CASE(E, CalibrationWithheld) NAME_CASE(E, InvalidInput))
SIMPLE_NAME(calibration::ParamStatus, NAME_CASE(E, Confirmed) NAME_CASE(E, Measured) NAME_CASE(E, Assumed)
            NAME_CASE(E, Pending) NAME_CASE(E, Unknown))
SIMPLE_NAME(calibration::ReferenceOrigin, NAME_CASE(E, Json) NAME_CASE(E, Session) NAME_CASE(E, Manual) NAME_CASE(E, Derived))
SIMPLE_NAME(result::CorrectionReason, NAME_CASE(E, None) NAME_CASE(E, NoBeam) NAME_CASE(E, NoTarget)
            NAME_CASE(E, NoCalibration))

// Valores ya serializados en JSON.
std::string j(double v) { const auto s = number(v); return s.empty() ? "null" : s; }
std::string j(bool v) { return v ? "true" : "false"; }
std::string j(std::uint64_t v) { return std::to_string(v); }
std::string j(int v) { return std::to_string(v); }
std::string j(const std::string& v) { return quote(v); }
std::string j(const char* v) { return quote(v); }
template <class T> std::string j(const std::optional<T>& v) { return v ? j(*v) : "null"; }

struct Obj
{
    std::string body;
    Obj& raw(const char* key, const std::string& value)
    {
        if (!body.empty()) body += ',';
        body += quote(key) + ':' + value;
        return *this;
    }
    template <class T> Obj& add(const char* key, const T& value) { return raw(key, j(value)); }
    std::string str() const { return '{' + body + '}'; }
};

template <class T, class F> std::string array(const std::vector<T>& items, F f)
{
    std::string out = "[";
    for (const auto& item : items)
    {
        if (out.size() > 1) out += ',';
        out += f(item);
    }
    return out + ']';
}

std::string strings(const std::vector<std::string>& v)
{
    return array(v, [](const std::string& s) { return quote(s); });
}

std::string deviation_json(const calibration::Deviation& d)
{
    const auto sky = d.sky.value_or(calibration::SkyOffset{});
    return Obj{}.add("dx_px", d.dx_px).add("dy_px", d.dy_px).add("dAzCosEl_arcsec", sky.dAzCosEl_arcsec)
        .add("dEl_arcsec", sky.dEl_arcsec).add("dAz_arcsec", sky.dAz_arcsec).add("daz_reason", name(sky.daz_reason))
        .add("reference_used", d.reference_used).add("reference_requested", d.reference_requested).str();
}

std::string vector_json(const result::VectorOutput& v)
{
    return Obj{}.add("dx_px", v.dx_px).add("dy_px", v.dy_px).add("centroid_x_px", v.centroid_x_px)
        .add("centroid_y_px", v.centroid_y_px).add("dAzCosEl_arcsec", v.dAzCosEl_arcsec).add("dEl_arcsec", v.dEl_arcsec)
        .add("dAz_arcsec", v.dAz_arcsec).add("daz_reason", name(v.daz_reason))
        .add("arcsec_unreliable", v.arcsec_unreliable).add("freshness", name(v.freshness))
        .add("source_frame_index", v.source_frame_index).add("age_frames", v.age_frames).add("age_s", v.age_s)
        .add("stale", v.stale).add("far_from_center", v.far_from_center).str();
}

const char* name(tracking::ResetReason v)
{
    using E = tracking::ResetReason;
    switch (v) { NAME_CASE(E, NewSeries) NAME_CASE(E, ModeChange) NAME_CASE(E, GeometryChange) NAME_CASE(E, Operator) }
    return "Unknown";
}

std::string causes_json(std::uint8_t mask)
{
    using C = tracking::UnstableCause;
    const std::pair<C, const char*> all[] = {{C::MountSignal, "MountSignal"}, {C::Jump, "Jump"}, {C::Blur, "Blur"},
        {C::GlobalChange, "GlobalChange"}, {C::Settling, "Settling"}};
    std::vector<std::string> names;
    for (const auto& [cause, text] : all)
        if (mask & static_cast<std::uint8_t>(cause)) names.emplace_back(text);
    return strings(names);
}

std::string transition_json(const tracking::Transition& t)
{
    return Obj{}.add("from", name(t.from)).add("to", name(t.to)).raw("unstable_causes", causes_json(t.unstable_causes))
        .add("lost_cause", name(t.lost_cause)).raw("reset", t.reset ? quote(name(*t.reset)) : "null").str();
}

}   // namespace

std::string jsonl_line(const result::FrameResult& r, const core::Pipeline::StepTiming& t, const std::string& error)
{
    const auto& c = r.counters;
    const auto counters = Obj{}.add("confirm_count", c.confirm_count).add("miss_count", c.miss_count)
        .add("stable_count", c.stable_count).add("holdoff_remaining", c.holdoff_remaining)
        .add("unstable_elapsed_frames", c.unstable_elapsed_frames).add("dropped", c.dropped).add("resets", c.resets).str();

    const auto& ref = r.reference;
    const auto reference = Obj{}.add("name", ref.name).add("requested_name", ref.requested_name)
        .add("status", name(ref.status)).add("origin", name(ref.origin)).add("x_px", ref.x_px).add("y_px", ref.y_px)
        .add("radius_px", ref.radius_px).str();

    std::string metrics = "null";
    if (const auto& m = r.target_metrics)
        metrics = Obj{}.add("fwhm_px", m->fwhm_px).add("fwhm_arcsec", m->fwhm_arcsec).add("peak_adu", m->peak_adu)
            .add("saturated", m->saturated).str();

    const auto& b = r.laser_beam;
    const auto beam = Obj{}.add("beam_seen", b.beam_seen).add("tip_x_px", b.tip_x_px).add("tip_y_px", b.tip_y_px)
        .add("aim_x_px", b.aim_x_px).add("aim_y_px", b.aim_y_px)
        .raw("aim_offset_arcsec", Obj{}.add("daz_cos_el", b.aim_offset_arcsec.daz_cos_el)
             .add("del", b.aim_offset_arcsec.del).str())
        .raw("correction", b.correction ? deviation_json(*b.correction) : "null")
        .add("correction_reason", name(b.correction_reason)).str();

    const auto stars = array(r.stars, [](const result::StarDetection& s) {
        return Obj{}.add("x_px", s.x_px).add("y_px", s.y_px).add("fwhm_px", s.fwhm_px).str();
    });

    Obj o;
    o.add("camera_id", r.camera_id).add("mode", name(r.mode)).add("frame_index", r.frame_index)
        .add("timestamp_utc", r.timestamp_utc).add("time_quality", name(r.time_quality))
        .add("session_state", name(r.session_state)).add("input_status", name(r.input_status))
        .add("track_state", name(r.track_state)).add("unstable_causes_mask", int(r.unstable_causes_mask))
        .raw("unstable_causes", strings(r.unstable_causes)).add("lost_cause", name(r.lost_cause))
        .add("mount_signal", name(r.mount_signal)).add("mount_link_lost", r.mount_link_lost)
        .add("laser_firing", name(r.laser_firing)).raw("counters", counters)
        .raw("transition", r.transition ? transition_json(*r.transition) : "null")
        .add("jump_check", name(r.jump_check)).raw("warnings", strings(r.warnings))
        .add("calibration_state", name(r.calibration_state)).add("calibration_provisional", r.calibration_provisional)
        .raw("reference", reference).raw("vector", r.vector ? vector_json(*r.vector) : "null")
        .raw("target_metrics", metrics).raw("laser_beam", beam).raw("stars", stars)
        .add("read_ms", t.read_ms).add("process_ms", t.process_ms)
        .raw("error", error.empty() ? "null" : quote(error));
    return o.str();
}

std::string csv_header()
{
    return "run_id,frame_index,timestamp_utc,time_quality,input_status,track_state,freshness,centroid_x_px,"
           "centroid_y_px,dx_px,dy_px,dAzCosEl_arcsec,dEl_arcsec,dAz_arcsec,daz_reason,read_ms,process_ms,saturated,"
           "beam_seen,tip_x_px,tip_y_px,aim_x_px,aim_y_px,aim_offset_daz_cos_el,aim_offset_del,correction_dx_px,"
           "correction_dy_px,correction_dAzCosEl_arcsec,correction_dEl_arcsec,correction_dAz_arcsec,"
           "correction_reason,error";
}

std::string csv_line(const std::string& run_id, const result::FrameResult& r, const core::Pipeline::StepTiming& t,
                     const std::string& error)
{
    const auto text = [](const std::string& s) {
        if (s.find_first_of(",\"\r\n") == std::string::npos) return s;
        std::string q = "\"";
        for (const char c : s) { if (c == '"') q += '"'; q += c; }
        return q + '"';
    };
    const auto opt = [](const std::optional<double>& v) { return v ? number(*v) : std::string(); };
    const auto& v = r.vector;
    const auto& b = r.laser_beam;
    const auto& corr = b.correction;
    const auto sky = corr && corr->sky ? *corr->sky : calibration::SkyOffset{};

    std::vector<std::string> f{
        text(run_id), std::to_string(r.frame_index),
        r.time_quality == frame_source::TimeQuality::Unknown ? "" : r.timestamp_utc.value_or(""),
        name(r.time_quality), name(r.input_status), name(r.track_state)};
    if (v)
        f.insert(f.end(), {name(v->freshness), number(v->centroid_x_px), number(v->centroid_y_px), number(v->dx_px),
                           number(v->dy_px), opt(v->dAzCosEl_arcsec), opt(v->dEl_arcsec), opt(v->dAz_arcsec),
                           name(v->daz_reason)});
    else
        f.insert(f.end(), 9, "");
    f.insert(f.end(), {number(t.read_ms), number(t.process_ms),
                       r.target_metrics ? j(r.target_metrics->saturated) : "", j(b.beam_seen), opt(b.tip_x_px),
                       opt(b.tip_y_px), opt(b.aim_x_px), opt(b.aim_y_px), number(b.aim_offset_arcsec.daz_cos_el),
                       number(b.aim_offset_arcsec.del), corr ? number(corr->dx_px) : "",
                       corr ? number(corr->dy_px) : "", opt(sky.dAzCosEl_arcsec), opt(sky.dEl_arcsec),
                       opt(sky.dAz_arcsec), name(b.correction_reason), text(error)});

    std::string line = f.front();
    for (std::size_t i = 1; i < f.size(); ++i) line += ',' + f[i];
    return line;
}

}   // namespace degoras::cli