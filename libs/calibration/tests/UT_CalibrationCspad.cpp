// Centro del C-SPAD (calibracion.md §4.4, test 15 de §14), sky_to_px y deviation_between (§11).

// C++ INCLUDES
#include <cmath>
#include <cstdio>
#include <limits>

// PROJECT INCLUDES
#include "calibration_test_support.hpp"

using namespace cal_test;

namespace
{

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

BoundCalibration bind_axis(const CalibrationSet& set, const SeriesInfo& s, std::optional<std::pair<double, double>> offset,
                           int k = 1)
{
    BindOptions o;
    o.reference = "receiver_axis";
    o.cspad_offset_arcsec = offset;
    o.reduction_k = k;
    return bind(set, s, o);
}

/// Ejemplo de §4.4: SFEL, 0,0758″/px, giro +1,0°, offset (+5″; −3″) → (1986,14; 1117,92).
void test_example()
{
    const CalibrationSet set = load_config([](json& j) {
        j["cameras"]["ASI585MC"]["cspad"]["offset_arcsec"]["daz_cos_el"] = 5.0;
        j["cameras"]["ASI585MC"]["cspad"]["offset_arcsec"]["del"] = -3.0;
    });
    const SeriesInfo sfel = full_series("ASI585MC");
    const BoundCalibration b = bind_axis(set, sfel, std::nullopt);
    CHECK(b.state == CalibrationState::Ready);
    CHECK(b.reference_name == "receiver_axis");
    CHECK(b.reference_status == ParamStatus::Assumed);   // el offset es un valor configurado, no una medida
    CHECK(b.reference_origin == ReferenceOrigin::Json);
    CHECK(b.warnings.empty());
    CHECK_NEAR(b.ref_x_px, 1986.14, 0.01);
    CHECK_NEAR(b.ref_y_px, 1117.92, 0.01);

    // Recorte y reducción se aplican después, como a cualquier punto (§4.4 punto 2).
    SeriesInfo crop = sfel;
    crop.roi_start_x = 1000;
    crop.roi_start_y = 500;
    crop.width = 1500;
    crop.height = 1000;
    const BoundCalibration bc = bind_axis(set, crop, std::nullopt);
    CHECK_NEAR(bc.ref_x_px, b.ref_x_px - 1000.0, 1e-9);
    CHECK_NEAR(bc.ref_y_px, b.ref_y_px - 500.0, 1e-9);
    const BoundCalibration b2 = bind_axis(set, sfel, std::nullopt, 2);
    CHECK_NEAR(b2.ref_x_px, (b.ref_x_px + 0.5) / 2.0 - 0.5, 1e-9);
    CHECK_NEAR(b2.ref_y_px, (b.ref_y_px + 0.5) / 2.0 - 0.5, 1e-9);
    // Otras referencias no se ven afectadas por el offset.
    BindOptions o;
    o.reference = "sensor_center";
    CHECK_NEAR(bind(set, sfel, o).ref_x_px, 1919.5, 1e-12);
}

void test_zero_offset_and_no_block()
{
    const SeriesInfo sfel = full_series("ASI585MC");
    {   // Offset (0, 0) del JSON: no cambia nada (centro del sensor, assumed).
        const CalibrationSet set = load_config();
        const BoundCalibration b = bind_axis(set, sfel, std::nullopt);
        CHECK(b.state == CalibrationState::Ready && b.warnings.empty());
        CHECK(b.reference_status == ParamStatus::Assumed);
        CHECK_NEAR(b.ref_x_px, 1919.5, 1e-12);
        CHECK_NEAR(b.ref_y_px, 1079.5, 1e-12);
    }
    {   // Sin bloque cspad: receiver_axis es el eje tal cual; un offset de sesión se ignora con aviso (SUPUESTO).
        const CalibrationSet set = load_config([](json& j) { j["cameras"]["ASI585MC"].erase("cspad"); });
        const BoundCalibration b = bind_axis(set, sfel, std::nullopt);
        CHECK(b.state == CalibrationState::Ready && b.warnings.empty());
        CHECK_NEAR(b.ref_x_px, 1919.5, 1e-12);
        const BoundCalibration s = bind_axis(set, sfel, std::pair<double, double>{5.0, -3.0});
        CHECK(s.state == CalibrationState::Ready && !s.warnings.empty());
        CHECK_NEAR(s.ref_x_px, 1919.5, 1e-12);
        CHECK_NEAR(s.ref_y_px, 1079.5, 1e-12);
    }
}

/// cspad_offset_arcsec manda sobre el del JSON y no lo modifica.
void test_session_offset()
{
    const CalibrationSet set = load_config([](json& j) {
        j["cameras"]["ASI585MC"]["cspad"]["offset_arcsec"]["daz_cos_el"] = 5.0;
        j["cameras"]["ASI585MC"]["cspad"]["offset_arcsec"]["del"] = -3.0;
    });
    const SeriesInfo sfel = full_series("ASI585MC");
    const BoundCalibration json_off = bind_axis(set, sfel, std::nullopt);
    // Con (0, 0) de sesión, manda la sesión: centro del sensor.
    const BoundCalibration zero = bind_axis(set, sfel, std::pair<double, double>{0.0, 0.0});
    CHECK_NEAR(zero.ref_x_px, 1919.5, 1e-12);
    CHECK_NEAR(zero.ref_y_px, 1079.5, 1e-12);
    CHECK(zero.reference_origin == ReferenceOrigin::Session && zero.reference_status == ParamStatus::Assumed);
    // Un offset opuesto lleva al punto simétrico respecto al eje.
    const BoundCalibration neg = bind_axis(set, sfel, std::pair<double, double>{-5.0, 3.0});
    CHECK_NEAR(neg.ref_x_px, 2.0 * 1919.5 - json_off.ref_x_px, 1e-9);
    CHECK_NEAR(neg.ref_y_px, 2.0 * 1079.5 - json_off.ref_y_px, 1e-9);
    // El JSON cargado no cambia.
    const CameraCalibration* cal = set.find("ASI585MC");
    CHECK(cal != nullptr && cal->cspad.has_value());
    CHECK_NEAR(cal->cspad->offset_daz_cos_el_arcsec, 5.0, 0.0);
    CHECK_NEAR(cal->cspad->offset_del_arcsec, -3.0, 0.0);
    // Y un bind posterior sin sesión vuelve al del JSON.
    CHECK_NEAR(bind_axis(set, sfel, std::nullopt).ref_x_px, json_off.ref_x_px, 1e-12);
    // Offset de sesión no finito: error de configuración, referencia frame_center y motivo.
    const BoundCalibration bad = bind_axis(set, sfel, std::pair<double, double>{kNaN, 1.0});
    CHECK(bad.state == CalibrationState::ReferenceUnusable);
    CHECK(bad.reference_name == "frame_center");
    CHECK(bad.reference_requested && *bad.reference_requested == "receiver_axis");
    CHECK(!bad.reasons.empty() && !bad.model.has_value());
}

/// Ida y vuelta (§14 test 15): el desvío del centro del C-SPAD respecto al eje, con to_sky, es el offset; con giro
/// positivo, negativo y cero y con mirrored verdadero y falso. Y sky_to_px → to_sky devuelve lo que se puso.
void test_round_trip()
{
    const SeriesInfo sfel = full_series("ASI585MC");
    const double rolls[] = {1.5, 0.0, -1.5};
    for (const bool mirrored : {false, true})
        for (const double roll : rolls)
        {
            const CalibrationSet set = load_config([&](json& j) {
                j["cameras"]["ASI585MC"]["mirrored"] = mirrored;
                j["cameras"]["ASI585MC"]["roll_deg"]["value"] = roll;
            });
            const std::pair<double, double> off{7.25, -4.5};
            const BoundCalibration axis = bind_axis(set, sfel, std::pair<double, double>{0.0, 0.0});
            const BoundCalibration cspad = bind_axis(set, sfel, off);
            CHECK(axis.model && cspad.model);
            const SkyOffset s = to_sky(axis, cspad.ref_x_px, cspad.ref_y_px, std::nullopt, BindOptions{});
            CHECK(s.dAzCosEl_arcsec && s.dEl_arcsec);
            CHECK_NEAR(*s.dAzCosEl_arcsec, off.first, 1e-9);
            CHECK_NEAR(*s.dEl_arcsec, off.second, 1e-9);

            const auto px = sky_to_px(axis, -12.0, 33.0);
            CHECK(px.has_value());
            const SkyOffset back = to_sky(axis, axis.ref_x_px + px->first, axis.ref_y_px + px->second, std::nullopt,
                                          BindOptions{});
            CHECK_NEAR(*back.dAzCosEl_arcsec, -12.0, 1e-9);
            CHECK_NEAR(*back.dEl_arcsec, 33.0, 1e-9);
        }
    // Con reducción k la escala del modelo es ×k: la inversa da píxeles reducidos y la vuelta sigue cerrando.
    const CalibrationSet set = load_config();
    const BoundCalibration b = bind_axis(set, sfel, std::pair<double, double>{0.0, 0.0}, 3);
    const auto px = sky_to_px(b, 20.0, -10.0);
    const auto px1 = sky_to_px(bind_axis(set, sfel, std::pair<double, double>{0.0, 0.0}, 1), 20.0, -10.0);
    CHECK(px && px1);
    CHECK_NEAR(px->first * 3.0, px1->first, 1e-9);
    CHECK_NEAR(px->second * 3.0, px1->second, 1e-9);
}

void test_sky_to_px_robust()
{
    const CalibrationSet set = load_config();
    const SeriesInfo sfel = full_series("ASI585MC");
    const BoundCalibration ok = bind_axis(set, sfel, std::nullopt);
    CHECK(sky_to_px(ok, 1.0, 1.0).has_value());
    CHECK(!sky_to_px(ok, kNaN, 1.0).has_value());
    CHECK(!sky_to_px(ok, 1.0, kInf).has_value());
    CHECK(!sky_to_px(ok, -kInf, 0.0).has_value());
    CHECK(!sky_to_px(ok, 1.0e308, 1.0e308).has_value());   // desbordaría los píxeles
    // Sin modelo: Missing (cámara sin calibración) y Mismatch (imagen de otro tamaño).
    SeriesInfo unknown = sfel;
    unknown.camera_id = "NO_EXISTE";
    CHECK(bind(set, unknown, BindOptions{}).state == CalibrationState::Missing);
    CHECK(!sky_to_px(bind(set, unknown, BindOptions{}), 1.0, 1.0).has_value());
    SeriesInfo big = sfel;
    big.width = 6248;
    big.height = 4176;
    const BoundCalibration mm = bind(set, big, BindOptions{});
    CHECK(mm.state == CalibrationState::Mismatch && !sky_to_px(mm, 1.0, 1.0).has_value());
    CHECK(!sky_to_px(BoundCalibration{}, 1.0, 1.0).has_value());
}

void test_deviation_between()
{
    const CalibrationSet set = load_config();
    const SeriesInfo sfel = full_series("ASI585MC");
    const BoundCalibration b = bind_axis(set, sfel, std::nullopt);
    // Valores: from − to, en píxeles y en cielo; el nombre lo pone quien llama.
    const Deviation d = deviation_between(b, 110.0, 50.0, 100.0, 60.0, std::nullopt, BindOptions{}, "aim_point");
    CHECK_NEAR(d.dx_px, 10.0, 1e-12);
    CHECK_NEAR(d.dy_px, -10.0, 1e-12);
    CHECK(d.reference_used == "aim_point" && !d.reference_requested);
    CHECK(d.sky && d.sky->dAzCosEl_arcsec && d.sky->dEl_arcsec);
    // Coincide con to_sky cuando el punto «to» es la referencia.
    const SkyOffset ref = to_sky(b, 130.0, 70.0, std::nullopt, BindOptions{});
    const Deviation same = deviation_between(b, 130.0, 70.0, b.ref_x_px, b.ref_y_px, std::nullopt, BindOptions{});
    CHECK(same.sky && same.reference_used.empty());
    CHECK_NEAR(*same.sky->dAzCosEl_arcsec, *ref.dAzCosEl_arcsec, 1e-12);
    CHECK_NEAR(*same.sky->dEl_arcsec, *ref.dEl_arcsec, 1e-12);
    // Antisimetría: cambiar from y to cambia el signo.
    const Deviation rev = deviation_between(b, 100.0, 60.0, 110.0, 50.0, std::nullopt, BindOptions{});
    CHECK_NEAR(*rev.sky->dEl_arcsec, -*d.sky->dEl_arcsec, 1e-12);
    // Con elevación: dAz y su origen.
    const Deviation el = deviation_between(b, 110.0, 50.0, 100.0, 60.0, Elevation{0.5, ElevationSource::Encoder},
                                           BindOptions{});
    CHECK(el.sky && el.sky->dAz_arcsec && el.sky->elevation_source == ElevationSource::Encoder);
    // NaN o infinito en cualquiera de los cuatro: solo píxeles, sin lanzar.
    for (int i = 0; i < 4; ++i)
        for (const double bad : {kNaN, kInf, -kInf})
        {
            double v[4] = {1.0, 2.0, 3.0, 4.0};
            v[i] = bad;
            const Deviation r = deviation_between(b, v[0], v[1], v[2], v[3], std::nullopt, BindOptions{}, "x");
            CHECK(!r.sky.has_value() && r.reference_used == "x");
        }
    // Sin modelo: solo píxeles.
    SeriesInfo unknown = sfel;
    unknown.camera_id = "NO_EXISTE";
    const Deviation nm = deviation_between(bind(set, unknown, BindOptions{}), 5.0, 5.0, 1.0, 2.0, std::nullopt,
                                           BindOptions{}, "aim_point");
    CHECK(!nm.sky.has_value());
    CHECK_NEAR(nm.dx_px, 4.0, 1e-12);
    CHECK_NEAR(nm.dy_px, 3.0, 1e-12);
}

}   // namespace

int main()
{
    test_example();
    test_zero_offset_and_no_block();
    test_session_offset();
    test_round_trip();
    test_sky_to_px_robust();
    test_deviation_between();
    std::puts("UT_CalibrationCspad: OK");
    return 0;
}
