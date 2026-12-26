// Valores no finitos, enumerados sin texto y entradas absurdas: la serialización nunca lanza ni deja un NaN en el JSON
// (contrato_salida.md §3, calibracion.md §13).

// C++ INCLUDES
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

// PROJECT INCLUDES
#include "example_frame.hpp"

using namespace result_test;

namespace
{

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

bool has_warning(const json& j, const std::string& text)
{
    for (const auto& w : j["warnings"])
        if (w.get<std::string>().find(text) != std::string::npos)
            return true;
    return false;
}

/// NaN e infinito salen como null y con un aviso que nombra el campo; el resto del JSON no cambia.
void test_non_finite()
{
    FrameResult r = nominal();
    r.warnings.push_back("aviso previo");
    r.vector->dAzCosEl_arcsec = kNaN;
    r.vector->dEl_arcsec = kInf;
    r.vector->dAz_arcsec = -kInf;
    r.vector->dx_px = kNaN;
    r.vector->age_s = kInf;
    r.reference.x_px = kNaN;
    r.target_metrics->fwhm_px = kInf;
    r.laser_beam.tip_x_px = kNaN;
    r.laser_beam.aim_offset_arcsec.del = kInf;
    r.stars.push_back(StarDetection{kNaN, 1.0, kInf});
    cal::Deviation d;
    d.dx_px = kInf;
    d.dy_px = 1.0;
    cal::SkyOffset s;
    s.dAzCosEl_arcsec = kNaN;
    s.dEl_arcsec = 2.0;
    d.sky = s;
    r.laser_beam.correction = d;

    const std::string text = to_json(r);
    CHECK(text.find("nan") == std::string::npos && text.find("inf") == std::string::npos);   // ni NaN ni inf en el texto
    const json j = json::parse(text, nullptr, false);
    CHECK(!j.is_discarded());

    const json& v = j["vector"];
    CHECK(v["dAzCosEl_arcsec"].is_null() && v["dEl_arcsec"].is_null() && v["dAz_arcsec"].is_null());
    CHECK(v["dx_px"].is_null() && v["age_s"].is_null());
    CHECK(v["dy_px"] == 8.1);   // lo que es finito se conserva
    CHECK(j["reference"]["x_px"].is_null() && j["reference"]["y_px"] == 2087.5);
    CHECK(j["target_metrics"]["fwhm_px"].is_null() && j["target_metrics"]["fwhm_arcsec"] == 4.25);
    CHECK(j["laser_beam"]["tip_x_px"].is_null());
    CHECK(j["laser_beam"]["aim_offset_arcsec"]["del"].is_null());
    CHECK(j["laser_beam"]["correction"]["dx_px"].is_null() && j["laser_beam"]["correction"]["dEl_arcsec"] == 2.0);
    CHECK(j["laser_beam"]["correction"]["dAzCosEl_arcsec"].is_null());
    CHECK(j["stars"][0]["x_px"].is_null() && j["stars"][0]["fwhm_px"].is_null() && j["stars"][0]["y_px"] == 1.0);

    // El aviso previo sigue el primero y hay uno por cada valor no finito, con el nombre del campo.
    CHECK(j["warnings"][0] == "aviso previo");
    CHECK(has_warning(j, "vector.dAzCosEl_arcsec") && has_warning(j, "vector.dEl_arcsec") &&
          has_warning(j, "vector.dAz_arcsec") && has_warning(j, "vector.dx_px") && has_warning(j, "vector.age_s"));
    CHECK(has_warning(j, "reference.x_px") && has_warning(j, "target_metrics.fwhm_px"));
    CHECK(has_warning(j, "laser_beam.tip_x_px") && has_warning(j, "laser_beam.aim_offset_arcsec.del"));
    CHECK(has_warning(j, "laser_beam.correction.dx_px") && has_warning(j, "laser_beam.correction.dAzCosEl_arcsec"));
    CHECK(has_warning(j, "stars[0].x_px") && has_warning(j, "stars[0].fwhm_px"));
    CHECK(j["warnings"].size() == 1 + 13);

    // Un fotograma sin valores no finitos no añade avisos.
    CHECK(serialize(nominal())["warnings"].empty());
}

/// Un valor de enumerado fuera de rango no tiene texto: null y aviso.
void test_enum_out_of_range()
{
    FrameResult r = nominal();
    r.track_state = static_cast<trk::TrackState>(99);
    r.mode = static_cast<trk::Mode>(-1);
    r.reference.origin = static_cast<cal::ReferenceOrigin>(77);
    r.vector->freshness = static_cast<trk::Freshness>(5);
    r.transition = trk::Transition{};
    r.transition->reset = static_cast<trk::ResetReason>(40);
    r.calibration_state = static_cast<cal::CalibrationState>(99);
    r.vector->daz_reason = static_cast<cal::DazReason>(99);
    const json j = serialize(r);
    CHECK(j["track_state"].is_null() && j["mode"].is_null() && j["reference"]["origin"].is_null());
    CHECK(j["vector"]["freshness"].is_null() && j["transition"]["reset"].is_null());
    CHECK(has_warning(j, "track_state") && has_warning(j, "mode") && has_warning(j, "reference.origin"));
    CHECK(has_warning(j, "vector.freshness") && has_warning(j, "transition.reset"));
    CHECK(j["calibration_state"].is_null() && j["vector"]["daz_reason"].is_null());
    CHECK(has_warning(j, "calibration_state") && has_warning(j, "vector.daz_reason"));
}

/// InvalidOptions e InvalidInput están en el contrato (§2, 24/12/2026): salen como texto, sin aviso.
void test_new_calibration_values()
{
    FrameResult r = nominal();
    r.calibration_state = cal::CalibrationState::InvalidOptions;
    r.vector->daz_reason = cal::DazReason::InvalidInput;
    cal::Deviation d;
    cal::SkyOffset s;
    s.daz_reason = cal::DazReason::InvalidInput;
    d.sky = s;
    r.laser_beam.correction = d;
    const json j = serialize(r);
    CHECK(j["calibration_state"] == "InvalidOptions" && j["vector"]["daz_reason"] == "InvalidInput");
    CHECK(j["laser_beam"]["correction"]["daz_reason"] == "InvalidInput");
    CHECK(j["warnings"].empty());
}

/// Ninguna entrada hace lanzar a to_json, y siempre sale JSON válido.
void test_never_throws()
{
    std::vector<FrameResult> inputs;
    inputs.push_back(FrameResult{});
    inputs.push_back(nominal());
    {   // texto que no es UTF-8 válido en una cadena y en un aviso
        FrameResult r = nominal();
        r.camera_id = std::string("ASI\xFF\xFE\x00", 6);
        r.warnings.push_back("\xC0\xAF roto");
        r.timestamp_utc = std::string("\x80\x81");
        inputs.push_back(r);
    }
    {   // textos enormes y muchas estrellas
        FrameResult r = nominal();
        r.warnings.assign(50, std::string(100000, 'x'));
        r.stars.assign(20000, StarDetection{1.0, 2.0, std::nullopt});
        inputs.push_back(r);
    }
    {   // todo no finito a la vez
        FrameResult r = nominal();
        r.vector->dx_px = r.vector->dy_px = r.vector->centroid_x_px = r.vector->centroid_y_px = kNaN;
        r.reference.x_px = r.reference.y_px = kInf;
        r.counters.dropped = std::numeric_limits<std::uint64_t>::max();
        r.frame_index = std::numeric_limits<std::uint64_t>::max();
        inputs.push_back(r);
    }
    for (const FrameResult& r : inputs)
    {
        for (const int indent : {-1, 0, 2, 100})
        {
            const std::string text = to_json(r, indent);
            const json j = json::parse(text, nullptr, false);
            CHECK(!j.is_discarded() && j.is_object());
            CHECK(j.contains("camera_id") && j.contains("warnings"));
        }
    }
}

}   // namespace

int main()
{
    test_non_finite();
    test_enum_out_of_range();
    test_new_calibration_values();
    test_never_throws();
    std::puts("UT_ResultRobust: OK");
    return 0;
}
