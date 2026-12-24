// El ejemplo de salida de contrato_salida.md §4 se reproduce exactamente. Se compara el JSON parseado, no el texto.

// C++ INCLUDES
#include <cstdio>

// PROJECT INCLUDES
#include "example_frame.hpp"

using namespace result_test;

int main()
{
    const json expected = json::parse(kExampleJson);

    // Compacto y con sangría dan el mismo documento.
    CHECK(serialize(nominal()) == expected);
    CHECK(serialize(nominal(), 2) == expected);

    // Esquema fijo: las claves de primer nivel son las del contrato, y cada opcional vacío viaja como null.
    const json j = serialize(nominal());
    CHECK(has_exactly_keys(j, {"camera_id", "mode", "frame_index", "timestamp_utc", "time_quality", "session_state",
                               "input_status", "track_state", "unstable_causes_mask", "unstable_causes", "lost_cause",
                               "mount_signal", "mount_link_lost", "laser_firing", "counters", "transition",
                               "calibration_state", "calibration_provisional", "reference", "vector", "target_metrics",
                               "laser_beam", "stars", "jump_check", "warnings"}));
    CHECK(j["transition"].is_null() && j["reference"]["requested_name"].is_null() && j["reference"]["radius_px"].is_null());
    CHECK(has_exactly_keys(j["vector"], {"dx_px", "dy_px", "centroid_x_px", "centroid_y_px", "dAzCosEl_arcsec", "dEl_arcsec",
                                         "dAz_arcsec", "daz_reason", "arcsec_unreliable", "freshness",
                                         "source_frame_index", "age_frames", "age_s", "stale", "far_from_center"}));
    CHECK(has_exactly_keys(j["laser_beam"], {"beam_seen", "tip_x_px", "tip_y_px", "aim_x_px", "aim_y_px",
                                             "aim_offset_arcsec", "correction", "correction_reason"}));

    // Cualquier otra serie de valores también da JSON válido: un fotograma por defecto (sin cámara ni hora).
    const json empty = serialize(FrameResult{});
    CHECK(empty["vector"].is_null() && empty["timestamp_utc"].is_null() && empty["warnings"].empty());
    CHECK(empty["track_state"] == "Searching" && empty["calibration_state"] == "Missing");

    std::puts("UT_ResultExample: OK");
    return 0;
}
