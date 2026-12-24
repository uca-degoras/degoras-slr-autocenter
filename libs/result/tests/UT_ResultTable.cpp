// Un test por fila de la tabla de casos límite de contrato_salida.md §4.

// C++ INCLUDES
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>

// PROJECT INCLUDES
#include "example_frame.hpp"

using namespace result_test;

namespace
{

bool has_warning(const json& j, const std::string& text)
{
    for (const auto& w : j["warnings"])
        if (w.get<std::string>().find(text) != std::string::npos)
            return true;
    return false;
}

/// Desvío solo en píxeles: calibración sin escala (Missing, Mismatch, ReferenceUnusable) o sin elevación.
void withhold_arcsec(FrameResult& r, cal::CalibrationState state)
{
    r.calibration_state = state;
    r.vector->dAzCosEl_arcsec.reset();
    r.vector->dEl_arcsec.reset();
    r.vector->dAz_arcsec.reset();
    r.vector->daz_reason = cal::DazReason::CalibrationWithheld;
}

/// Un vector congelado: Held, con edad.
void make_held(FrameResult& r, std::uint64_t source, std::uint64_t age_frames, double age_s)
{
    r.vector->freshness = trk::Freshness::Held;
    r.vector->source_frame_index = source;
    r.vector->age_frames = age_frames;
    r.vector->age_s = age_s;
}

// Fila 1: búsqueda inicial, sin vector previo que congelar.
void row_initial_search()
{
    FrameResult r = nominal();
    r.track_state = trk::TrackState::Searching;
    r.vector.reset();
    r.target_metrics.reset();
    const json j = serialize(r);
    CHECK(j["input_status"] == "Ok" && j["track_state"] == "Searching");
    CHECK(j.contains("vector") && j["vector"].is_null());
}

// Fila 2: seguimiento normal con calibración lista.
void row_normal_tracking()
{
    const json j = serialize(nominal());
    CHECK(j["input_status"] == "Ok" && j["track_state"] == "Tracking");
    const json& v = j["vector"];
    CHECK(v["freshness"] == "Fresh" && v["age_frames"] == 0 && v["stale"] == false);
    CHECK(v["arcsec_unreliable"] == false);
    CHECK(v["dAzCosEl_arcsec"].is_number() && v["dEl_arcsec"].is_number() && v["dAz_arcsec"].is_number());
}

// Fila 3: elevación desconocida.
void row_elevation_unknown()
{
    FrameResult r = nominal();
    r.vector->dAz_arcsec.reset();
    r.vector->daz_reason = cal::DazReason::ElevationUnavailable;
    const json v = serialize(r)["vector"];
    CHECK(v["dAzCosEl_arcsec"].is_number() && v["dEl_arcsec"].is_number());
    CHECK(v["dAz_arcsec"].is_null() && v["daz_reason"] == "ElevationUnavailable");
}

// Fila 4: cerca del cénit.
void row_near_zenith()
{
    FrameResult r = nominal();
    r.vector->dAz_arcsec.reset();
    r.vector->daz_reason = cal::DazReason::NearZenith;
    const json v = serialize(r)["vector"];
    CHECK(v["dAzCosEl_arcsec"].is_number() && v["dEl_arcsec"].is_number());
    CHECK(v["dAz_arcsec"].is_null() && v["daz_reason"] == "NearZenith");
}

// Fila 5: calibración Missing, Mismatch o ReferenceUnusable.
void row_calibration_withheld()
{
    struct Case
    {
        cal::CalibrationState state;
        const char* text;
    };
    for (const Case c : {Case{cal::CalibrationState::Missing, "Missing"}, Case{cal::CalibrationState::Mismatch, "Mismatch"},
                         Case{cal::CalibrationState::ReferenceUnusable, "ReferenceUnusable"}})
    {
        FrameResult r = nominal();
        withhold_arcsec(r, c.state);
        if (c.state == cal::CalibrationState::ReferenceUnusable)
        {
            // Según el contrato, píxeles respecto a frame_center e indicando la referencia pedida.
            r.reference.name = "frame_center";
            r.reference.requested_name = "field_stop";
        }
        const json j = serialize(r);
        CHECK(j["input_status"] == "Ok" && j["track_state"] == "Tracking");
        CHECK(j["calibration_state"] == c.text);
        const json& v = j["vector"];
        CHECK(v["dx_px"].is_number() && v["dy_px"].is_number());
        CHECK(v["dAzCosEl_arcsec"].is_null() && v["dEl_arcsec"].is_null() && v["dAz_arcsec"].is_null());
        CHECK(v["daz_reason"] == "CalibrationWithheld");
        if (c.state == cal::CalibrationState::ReferenceUnusable)
            CHECK(j["reference"]["name"] == "frame_center" && j["reference"]["requested_name"] == "field_stop");
        else
            CHECK(j["reference"]["requested_name"].is_null());
    }
}

// Fila de InvalidOptions (24/12/2026): píxeles, arcsec retenidos y CalibrationWithheld.
void row_invalid_options()
{
    FrameResult r = nominal();
    withhold_arcsec(r, cal::CalibrationState::InvalidOptions);
    const json j = serialize(r);
    CHECK(j["input_status"] == "Ok" && j["track_state"] == "Tracking");
    CHECK(j["calibration_state"] == "InvalidOptions");
    const json& v = j["vector"];
    CHECK(v["dx_px"].is_number() && v["dy_px"].is_number());
    CHECK(v["dAzCosEl_arcsec"].is_null() && v["dEl_arcsec"].is_null() && v["dAz_arcsec"].is_null());
    CHECK(v["daz_reason"] == "CalibrationWithheld");
    CHECK(j["warnings"].empty());
}

// Fila de InvalidInput (24/12/2026): arcsec a null y motivo InvalidInput; el estado de la calibración no cambia.
void row_invalid_input()
{
    FrameResult r = nominal();
    r.vector->dAzCosEl_arcsec.reset();
    r.vector->dEl_arcsec.reset();
    r.vector->dAz_arcsec.reset();
    r.vector->daz_reason = cal::DazReason::InvalidInput;
    const json j = serialize(r);
    CHECK(j["calibration_state"] == "Ready");
    const json& v = j["vector"];
    CHECK(v["dAzCosEl_arcsec"].is_null() && v["dEl_arcsec"].is_null() && v["dAz_arcsec"].is_null());
    CHECK(v["daz_reason"] == "InvalidInput");
    CHECK(j["warnings"].empty());
}

// Fila 6: modo Beam, offset (0, 0), sin calibración.
void row_beam_no_calibration()
{
    for (const trk::TrackState state : {trk::TrackState::Tracking, trk::TrackState::Unstable, trk::TrackState::Lost})
    {
        FrameResult r = nominal();
        r.mode = trk::Mode::Beam;
        r.track_state = state;
        withhold_arcsec(r, cal::CalibrationState::Missing);
        r.laser_beam.beam_seen = true;
        r.laser_beam.tip_x_px = 3100.0;
        r.laser_beam.tip_y_px = 2100.0;
        r.laser_beam.aim_x_px = 3111.1;      // con offset (0, 0), el punto de apuntado es la posición del objeto
        r.laser_beam.aim_y_px = 2095.6;
        cal::Deviation d;
        d.dx_px = -11.1;
        d.dy_px = 4.4;
        d.reference_used = "aim_point";      // no se serializa (§3)
        r.laser_beam.correction = d;         // sin sky: solo píxeles
        r.laser_beam.correction_reason = CorrectionReason::None;

        const json j = serialize(r);
        CHECK(j["input_status"] == "Ok" && j["mode"] == "Beam");
        // El estado puede ser cualquiera de los tres (Tracking, Unstable o Lost).
        CHECK(j["track_state"] == (state == trk::TrackState::Tracking ? "Tracking"
                                   : state == trk::TrackState::Unstable ? "Unstable" : "Lost"));
        const json& c = j["laser_beam"]["correction"];
        CHECK(has_exactly_keys(c, {"dx_px", "dy_px", "dAzCosEl_arcsec", "dEl_arcsec", "dAz_arcsec", "daz_reason"}));
        CHECK_NEAR(c["dx_px"].get<double>(), -11.1, 1e-12);
        CHECK_NEAR(c["dy_px"].get<double>(), 4.4, 1e-12);
        CHECK(c["dAzCosEl_arcsec"].is_null() && c["dEl_arcsec"].is_null() && c["dAz_arcsec"].is_null());
        CHECK(c["daz_reason"] == "CalibrationWithheld");
        CHECK(j["laser_beam"]["correction_reason"] == "None");
        CHECK(!c.contains("reference_used"));
    }
    {   // Con offset distinto de (0, 0): correction null y NoCalibration.
        FrameResult r = nominal();
        r.mode = trk::Mode::Beam;
        withhold_arcsec(r, cal::CalibrationState::Missing);
        r.laser_beam.beam_seen = true;
        r.laser_beam.tip_x_px = 3100.0;
        r.laser_beam.tip_y_px = 2100.0;
        r.laser_beam.aim_offset_arcsec = AimOffsetOutput{-5.0, -3.0};
        r.laser_beam.correction.reset();
        r.laser_beam.correction_reason = CorrectionReason::NoCalibration;
        const json lb = serialize(r)["laser_beam"];
        CHECK(lb["correction"].is_null() && lb["correction_reason"] == "NoCalibration");
        CHECK(lb["aim_offset_arcsec"]["daz_cos_el"] == -5.0 && lb["aim_offset_arcsec"]["del"] == -3.0);
        CHECK(lb["aim_x_px"].is_null());
    }
    {   // Con calibración y elevación, la corrección lleva los arcsec y el dAz de encoder.
        FrameResult r = nominal();
        r.mode = trk::Mode::Beam;
        r.laser_beam.beam_seen = true;
        cal::Deviation d;
        d.dx_px = 10.0;
        d.dy_px = -2.0;
        cal::SkyOffset s;
        s.dAzCosEl_arcsec = 19.3;
        s.dEl_arcsec = 3.1;
        s.dAz_arcsec = 27.3;
        s.daz_reason = cal::DazReason::None;
        s.elevation_source = cal::ElevationSource::Encoder;   // no figura en el contrato: no se serializa
        d.sky = s;
        r.laser_beam.correction = d;
        r.laser_beam.correction_reason = CorrectionReason::None;
        const json c = serialize(r)["laser_beam"]["correction"];
        CHECK(has_exactly_keys(c, {"dx_px", "dy_px", "dAzCosEl_arcsec", "dEl_arcsec", "dAz_arcsec", "daz_reason"}));
        CHECK(c["dAzCosEl_arcsec"] == 19.3 && c["dEl_arcsec"] == 3.1 && c["dAz_arcsec"] == 27.3 && c["daz_reason"] == "None");
    }
}

// Fila 7: calibración MismatchAccepted.
void row_mismatch_accepted()
{
    FrameResult r = nominal();
    r.calibration_state = cal::CalibrationState::MismatchAccepted;
    r.vector->arcsec_unreliable = true;
    r.warnings.push_back("arcsec publicados con un desajuste de calibración aceptado");
    const json j = serialize(r);
    CHECK(j["calibration_state"] == "MismatchAccepted");
    CHECK(j["vector"]["arcsec_unreliable"] == true);
    CHECK(j["vector"]["dAzCosEl_arcsec"].is_number() && j["vector"]["dEl_arcsec"].is_number());
    CHECK(has_warning(j, "desajuste"));
}

// Fila 8: pérdida temporal o maniobra de montura: vector Held con su edad.
void row_held_vector()
{
    for (const trk::TrackState state : {trk::TrackState::Unstable, trk::TrackState::Lost})
    {
        FrameResult r = nominal();
        r.frame_index = 50;
        r.track_state = state;
        r.unstable_causes_mask = state == trk::TrackState::Unstable ? static_cast<std::uint8_t>(trk::UnstableCause::MountSignal) : 0;
        r.unstable_causes = state == trk::TrackState::Unstable ? std::vector<std::string>{"MountSignal"} : std::vector<std::string>{};
        r.mount_signal = trk::MountSignalStatus::Active;
        make_held(r, 42, 8, 0.8);
        const json j = serialize(r);
        CHECK(j["input_status"] == "Ok" && j["track_state"] == (state == trk::TrackState::Unstable ? "Unstable" : "Lost"));
        const json& v = j["vector"];
        CHECK(v["freshness"] == "Held" && v["source_frame_index"] == 42 && v["age_frames"] == 8);
        CHECK(v["age_s"] == 0.8 && v["stale"] == false);
        if (state == trk::TrackState::Unstable)
            CHECK(j["unstable_causes_mask"] == 1 && j["unstable_causes"].size() == 1 && j["unstable_causes"][0] == "MountSignal");
    }
}

// Fila 9: fotograma ilegible o corrupto.
void row_unreadable_frame()
{
    for (const trk::TrackState state : {trk::TrackState::Searching, trk::TrackState::Tracking, trk::TrackState::Unstable,
                                        trk::TrackState::Lost})
    {
        FrameResult r = nominal();
        r.frame_index = 60;
        r.input_status = trk::InputStatus::NoImage;
        r.track_state = state;
        r.target_metrics.reset();
        r.laser_beam = LaserBeamOutput{};   // beam_seen = false, correction vacía, NoBeam
        r.stars.clear();
        r.warnings.push_back("fotograma ilegible");
        if (state == trk::TrackState::Searching)
            r.vector.reset();               // sin objetivo confirmado: null
        else
            make_held(r, 42, 18, 1.8);      // con objetivo confirmado: el último vector, Held
        if (state == trk::TrackState::Lost)
            r.lost_cause = trk::LostCause::NoImage;

        const json j = serialize(r);
        CHECK(j["input_status"] == "NoImage");
        if (state == trk::TrackState::Searching)
            CHECK(j["vector"].is_null());
        else
            CHECK(j["vector"]["freshness"] == "Held");
        CHECK(j["lost_cause"] == (state == trk::TrackState::Lost ? "NoImage" : "None"));
        CHECK(j["target_metrics"].is_null());
        CHECK(j["laser_beam"]["beam_seen"] == false && j["laser_beam"]["correction"].is_null());
        CHECK(j["laser_beam"]["correction_reason"] == "NoBeam");
        CHECK(j["stars"].is_array() && j["stars"].empty());
        CHECK(has_warning(j, "ilegible"));
    }
}

// Complementos del contrato: una estrella, una transición y una referencia field_stop, con el esquema fijo de §3.
void blocks_with_values()
{
    FrameResult r = nominal();
    r.stars.push_back(StarDetection{100.5, 200.25, 2.5});
    r.stars.push_back(StarDetection{300.0, 400.0, std::nullopt});
    r.reference.name = "field_stop";
    r.reference.status = cal::ParamStatus::Measured;
    r.reference.origin = cal::ReferenceOrigin::Session;
    r.reference.radius_px = 480.0;
    trk::Transition t;
    t.from = trk::TrackState::Tracking;
    t.to = trk::TrackState::Lost;
    t.lost_cause = trk::LostCause::TargetNotFound;
    r.transition = t;
    const json j = serialize(r);
    CHECK(j["stars"].size() == 2 && j["stars"][0]["fwhm_px"] == 2.5 && j["stars"][1]["fwhm_px"].is_null());
    CHECK(j["reference"]["origin"] == "Session" && j["reference"]["status"] == "Measured" && j["reference"]["radius_px"] == 480.0);
    CHECK(j["transition"]["from"] == "Tracking" && j["transition"]["to"] == "Lost");
    CHECK(j["transition"]["lost_cause"] == "TargetNotFound" && j["transition"]["reset"].is_null());
}

}   // namespace

int main()
{
    row_initial_search();
    row_normal_tracking();
    row_elevation_unknown();
    row_near_zenith();
    row_calibration_withheld();
    row_invalid_options();
    row_invalid_input();
    row_beam_no_calibration();
    row_mismatch_accepted();
    row_held_vector();
    row_unreadable_frame();
    blocks_with_values();
    std::puts("UT_ResultTable: OK");
    return 0;
}
