// Ayudas comunes de los tests de result: el fotograma del ejemplo de contrato_salida.md §4 (nominal, con calibración
// activa) y su JSON, copiado del contrato.

#pragma once

// C++ INCLUDES
#include <string>

// THIRD PARTY INCLUDES
#include <nlohmann/json.hpp>

// PROJECT INCLUDES
#include "check.h"
#include "degoras/result/serialize.hpp"

namespace result_test
{

using json = nlohmann::json;
using namespace degoras::result;
namespace cal = degoras::calibration;
namespace trk = degoras::tracking;

/// El ejemplo de contrato_salida.md §4 (seguimiento nominal, Satellite, ASI2600MM, fotograma 42).
inline const char* const kExampleJson = R"JSON({
  "camera_id": "ASI2600MM",
  "mode": "Satellite",
  "frame_index": 42,
  "timestamp_utc": "2026-12-07T18:30:12.450Z",
  "time_quality": "Measured",
  "session_state": "Running",
  "input_status": "Ok",
  "track_state": "Tracking",
  "unstable_causes_mask": 0,
  "unstable_causes": [],
  "lost_cause": "None",
  "mount_signal": "Inactive",
  "mount_link_lost": false,
  "laser_firing": "NotConfigured",
  "counters": {
    "confirm_count": 5,
    "miss_count": 0,
    "stable_count": 0,
    "holdoff_remaining": 0,
    "unstable_elapsed_frames": 0,
    "dropped": 0,
    "resets": 0
  },
  "transition": null,
  "calibration_state": "Ready",
  "calibration_provisional": true,
  "reference": {
    "name": "sensor_center",
    "requested_name": null,
    "status": "Confirmed",
    "origin": "Derived",
    "x_px": 3123.5,
    "y_px": 2087.5,
    "radius_px": null
  },
  "vector": {
    "dx_px": -12.4,
    "dy_px": 8.1,
    "centroid_x_px": 3111.1,
    "centroid_y_px": 2095.6,
    "dAzCosEl_arcsec": -23.75,
    "dEl_arcsec": -15.97,
    "dAz_arcsec": -33.59,
    "daz_reason": "None",
    "arcsec_unreliable": false,
    "freshness": "Fresh",
    "source_frame_index": 42,
    "age_frames": 0,
    "age_s": 0.0,
    "stale": false,
    "far_from_center": false
  },
  "target_metrics": {
    "fwhm_px": 2.2,
    "fwhm_arcsec": 4.25,
    "peak_adu": 41120.0,
    "saturated": false
  },
  "laser_beam": {
    "beam_seen": false,
    "tip_x_px": null,
    "tip_y_px": null,
    "aim_x_px": null,
    "aim_y_px": null,
    "aim_offset_arcsec": { "daz_cos_el": 0.0, "del": 0.0 },
    "correction": null,
    "correction_reason": "NoBeam"
  },
  "stars": [],
  "jump_check": "ArcsecScale",
  "warnings": []
})JSON";

/// El mismo fotograma, construido a mano.
inline FrameResult nominal()
{
    FrameResult r;
    r.camera_id = "ASI2600MM";
    r.mode = trk::Mode::Satellite;
    r.frame_index = 42;
    r.timestamp_utc = "2026-12-07T18:30:12.450Z";
    r.time_quality = frame_source::TimeQuality::Measured;
    r.session_state = trk::SessionState::Running;
    r.input_status = trk::InputStatus::Ok;
    r.track_state = trk::TrackState::Tracking;
    r.unstable_causes_mask = 0;
    r.lost_cause = trk::LostCause::None;
    r.mount_signal = trk::MountSignalStatus::Inactive;
    r.mount_link_lost = false;
    r.laser_firing = trk::LaserFiringStatus::NotConfigured;
    r.counters.confirm_count = 5;
    r.calibration_state = cal::CalibrationState::Ready;
    r.calibration_provisional = true;
    r.reference.name = "sensor_center";
    r.reference.status = cal::ParamStatus::Confirmed;
    r.reference.origin = cal::ReferenceOrigin::Derived;
    r.reference.x_px = 3123.5;
    r.reference.y_px = 2087.5;

    VectorOutput v;
    v.dx_px = -12.4;
    v.dy_px = 8.1;
    v.centroid_x_px = 3111.1;
    v.centroid_y_px = 2095.6;
    v.dAzCosEl_arcsec = -23.75;
    v.dEl_arcsec = -15.97;
    v.dAz_arcsec = -33.59;
    v.daz_reason = cal::DazReason::None;
    v.freshness = trk::Freshness::Fresh;
    v.source_frame_index = 42;
    v.age_frames = 0;
    v.age_s = 0.0;
    r.vector = v;

    TargetMetrics m;
    m.fwhm_px = 2.2;
    m.fwhm_arcsec = 4.25;
    m.peak_adu = 41120.0;
    r.target_metrics = m;

    r.jump_check = trk::JumpCheck::ArcsecScale;
    return r;
}

/// Serializa y parsea; el test falla si el texto no es JSON válido.
inline json serialize(const FrameResult& r, int indent = -1)
{
    const json j = json::parse(to_json(r, indent), nullptr, false);
    CHECK(!j.is_discarded());
    return j;
}

/// ¿Tiene el objeto exactamente estas claves?
inline bool has_exactly_keys(const json& j, std::initializer_list<const char*> keys)
{
    if (!j.is_object() || j.size() != keys.size())
        return false;
    for (const char* k : keys)
        if (!j.contains(k))
            return false;
    return true;
}

}   // namespace result_test
