// Conversión píxel -> cielo (docs/diseno/calibracion.md §14, tests 1, 2, 3, 4, 6, 8 y 12).
// Los valores de referencia salen de dpot (rasaCamera, sfelReceiverCamera, frameToMount), de las tablas de §2.3 y de
// prototypes/python/calibracion_oraculo.py; las calibraciones, de config/calibration.json.

// C++ INCLUDES
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <string>

// THIRD PARTY INCLUDES
#include <nlohmann/json.hpp>

// PROJECT INCLUDES
#include "check.h"
#include "degoras/calibration/bind.hpp"
#include "detection/bayer.h"
#include "pointing/camera_model.h"

using namespace degoras::calibration;
using json = nlohmann::json;
namespace pointing = dpot::pointing;

namespace
{

constexpr double kPi = 3.14159265358979323846;
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

/// Serie de fotograma completo de cada cámara del proyecto (calibracion.md §3).
frame_source::SeriesInfo full_series(const std::string& id)
{
    frame_source::SeriesInfo s;
    s.camera_id = id;
    if (id == "ASI585MC")
    {
        s.width = 3840;
        s.height = 2160;
        s.sensor_pattern = frame_source::PixelFormat::BayerRGGB;
        s.acquisition_flip = frame_source::FlipMode::None;
    }
    else
    {
        s.width = 6248;
        s.height = 4176;
        s.sensor_pattern = frame_source::PixelFormat::Mono;
        s.acquisition_flip = frame_source::FlipMode::Horizontal;
    }
    return s;
}

/// Carga config/calibration.json con una edición opcional (para probar otros giros, escalas o espejos).
CalibrationSet load_config(const std::function<void(json&)>& edit = nullptr)
{
    std::ifstream in(CALIBRATION_JSON_PATH, std::ios::binary);
    CHECK(in.good());
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    json j = json::parse(text, nullptr, false);
    CHECK(!j.is_discarded());
    if (edit)
        edit(j);
    const LoadResult r = CalibrationSet::load_text(j.dump());
    CHECK(r.errors.empty());
    CHECK(r.set.has_value());
    return *r.set;
}

BoundCalibration bound_ready(const CalibrationSet& set, const std::string& id, const BindOptions& options = {})
{
    const BoundCalibration b = bind(set, full_series(id), options);
    CHECK(b.state == CalibrationState::Ready);
    CHECK(b.model.has_value());
    return b;
}

/// Desvío en el cielo de un centroide, con las dos componentes presentes.
SkyOffset sky_at(const BoundCalibration& b, double x, double y)
{
    const SkyOffset s = to_sky(b, x, y, std::nullopt, BindOptions{});
    CHECK(s.dAzCosEl_arcsec.has_value() && s.dEl_arcsec.has_value());
    return s;
}

// ---------------------------------------------------------------------------------------------------------------------
// Test 1: el JSON reproduce los modelos de dpot.

void test_oracle_dpot()
{
    const CalibrationSet set = load_config();
    const double cardinal[4][2] = {{100, 0}, {-100, 0}, {0, 100}, {0, -100}};

    {   // SFEL: idéntica al oráculo, con 1e-9.
        const BoundCalibration b = bound_ready(set, "ASI585MC");
        const pointing::CameraModel oracle = pointing::sfelReceiverCamera();
        CHECK_NEAR(b.model->arcsecPerPixel, oracle.arcsecPerPixel, 1e-12);
        CHECK_NEAR(b.model->rollDeg, oracle.rollDeg, 1e-12);
        CHECK(b.model->mirrored == oracle.mirrored);
        CHECK_NEAR(b.ref_x_px, oracle.axisX, 1e-9);   // el eje por defecto es el centro del sensor
        CHECK_NEAR(b.ref_y_px, oracle.axisY, 1e-9);
        for (const auto& v : cardinal)
        {
            const SkyOffset s = sky_at(b, b.ref_x_px + v[0], b.ref_y_px + v[1]);
            const pointing::MountOffset e = pointing::frameToMount(oracle, v[0], v[1]);
            CHECK_NEAR(*s.dAzCosEl_arcsec, e.dAzCosEl, 1e-9);
            CHECK_NEAR(*s.dEl_arcsec, e.dEl, 1e-9);
        }
    }
    {   // RASA (a): contra el oráculo con la escala del JSON (1,9325), con 1e-9.
        const BoundCalibration b = bound_ready(set, "ASI2600MM");
        pointing::CameraModel oracle = pointing::rasaCamera();
        oracle.arcsecPerPixel = 1.9325;
        CHECK_NEAR(b.model->rollDeg, oracle.rollDeg, 1e-12);
        CHECK(b.model->mirrored == oracle.mirrored);
        CHECK_NEAR(b.ref_x_px, oracle.axisX, 1e-9);
        CHECK_NEAR(b.ref_y_px, oracle.axisY, 1e-9);
        for (const auto& v : cardinal)
        {
            const SkyOffset s = sky_at(b, b.ref_x_px + v[0], b.ref_y_px + v[1]);
            const pointing::MountOffset e = pointing::frameToMount(oracle, v[0], v[1]);
            CHECK_NEAR(*s.dAzCosEl_arcsec, e.dAzCosEl, 1e-9);
            CHECK_NEAR(*s.dEl_arcsec, e.dEl, 1e-9);
        }
        // RASA (b): contra rasaCamera() sin corregir, la diferencia relativa es solo la de la escala (+0,0259 %).
        const pointing::CameraModel raw = pointing::rasaCamera();
        const double expected_ratio = 1.9325 / 1.932 - 1.0;
        for (const auto& v : cardinal)
        {
            const SkyOffset s = sky_at(b, b.ref_x_px + v[0], b.ref_y_px + v[1]);
            const pointing::MountOffset e = pointing::frameToMount(raw, v[0], v[1]);
            CHECK_NEAR(*s.dAzCosEl_arcsec / e.dAzCosEl - 1.0, expected_ratio, 1e-6);
            CHECK_NEAR(*s.dEl_arcsec / e.dEl - 1.0, expected_ratio, 1e-6);
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Test 2: tabla de §2.3, con 1e-3″.

struct Row
{
    const char* name;
    const char* camera;
    double x, y;
    const char* reference;   // vacío = default_reference (sensor_center)
    double daz_cos_el, del;
};

void check_rows(const CalibrationSet& set, const Row* rows, std::size_t n)
{
    for (std::size_t i = 0; i < n; ++i)
    {
        const Row& r = rows[i];
        BindOptions o;
        o.reference = r.reference;
        const BoundCalibration b = bound_ready(set, r.camera, o);
        const SkyOffset s = sky_at(b, r.x, r.y);
        std::fprintf(stderr, "fila '%s'\n", r.name);
        CHECK_NEAR(*s.dAzCosEl_arcsec, r.daz_cos_el, 1e-3);
        CHECK_NEAR(*s.dEl_arcsec, r.del, 1e-3);
    }
}

void test_table_2_3()
{
    const Row sfel[] = {
        {"SFEL 100 px a la derecha", "ASI585MC", 2019.5, 1079.5, "", 7.579, -0.132},
        {"SFEL 100 px hacia arriba", "ASI585MC", 1919.5, 979.5, "", 0.132, 7.579},
        {"SFEL (2000; 1000) respecto al centro", "ASI585MC", 2000.0, 1000.0, "", 6.206, 5.919},
        {"SFEL (2000; 1000) respecto al diafragma", "ASI585MC", 2000.0, 1000.0, "field_stop", 2.902, 12.057},
        {"SFEL Matar", "ASI585MC", 1689.6, 1607.6, "", -18.122, -39.720},
    };
    check_rows(load_config(), sfel, sizeof(sfel) / sizeof(sfel[0]));

    // La tabla de la RASA es con la escala de rasaCamera() (1,932): se prueba con el JSON editado a ese valor.
    const CalibrationSet rasa_1932 = load_config([](json& j) { j["cameras"]["ASI2600MM"]["arcsec_per_px"]["value"] = 1.932; });
    const Row rasa[] = {
        {"RASA 100 px a la derecha", "ASI2600MM", 3223.5, 2087.5, "", 193.183, 2.563},
        {"RASA 100 px hacia arriba", "ASI2600MM", 3123.5, 1987.5, "", -2.563, 193.183},
        {"RASA (3500; 2000) respecto al centro", "ASI2600MM", 3500.0, 2000.0, "", 725.092, 178.683},
    };
    check_rows(rasa_1932, rasa, sizeof(rasa) / sizeof(rasa[0]));

    // Con la escala del JSON (1,9325) los valores que da §2.3 y el oráculo de Python son estos.
    const Row rasa_json[] = {
        {"RASA 1,9325 100 px a la derecha", "ASI2600MM", 3223.5, 2087.5, "", 193.233, 2.564},
        {"RASA 1,9325 (3500; 2000)", "ASI2600MM", 3500.0, 2000.0, "", 725.280, 178.729},
    };
    check_rows(load_config(), rasa_json, sizeof(rasa_json) / sizeof(rasa_json[0]));
}

// ---------------------------------------------------------------------------------------------------------------------
// Test 3: Matar frente a lo que da el ROA (−18″; −40″), con 0,5″.

void test_matar()
{
    const BoundCalibration b = bound_ready(load_config(), "ASI585MC");
    const SkyOffset s = sky_at(b, 1689.6, 1607.6);
    CHECK_NEAR(*s.dAzCosEl_arcsec, -18.0, 0.5);
    CHECK_NEAR(*s.dEl_arcsec, -40.0, 0.5);
}

// ---------------------------------------------------------------------------------------------------------------------
// Test 4: ida y vuelta con la inversa de §2.2, con giro positivo, negativo y cero y con y sin espejo.

void test_round_trip()
{
    const double rolls[] = {1.0, -0.76, 0.0};
    for (const char* camera : {"ASI585MC", "ASI2600MM"})
        for (const double roll : rolls)
            for (const bool mirrored : {false, true})
            {
                const CalibrationSet set = load_config([&](json& j) {
                    j["cameras"][camera]["roll_deg"]["value"] = roll;
                    j["cameras"][camera]["mirrored"] = mirrored;
                });
                const BoundCalibration b = bound_ready(set, camera);
                const double scale = b.model->arcsecPerPixel;

                const double a = 12.3, d = -7.7;   // desvío elegido (dAz·cos El, dEl), arcsec
                const double r = roll * kPi / 180.0;
                const double ux = a * std::cos(r) - d * std::sin(r);   // inversa de la rotación de §2.2
                const double uy = a * std::sin(r) + d * std::cos(r);
                const double dx = (mirrored ? -ux : ux) / scale;
                const double dy = -uy / scale;                           // y crece hacia −El

                const SkyOffset s = sky_at(b, b.ref_x_px + dx, b.ref_y_px + dy);
                CHECK_NEAR(*s.dAzCosEl_arcsec, a, 1e-9);
                CHECK_NEAR(*s.dEl_arcsec, d, 1e-9);
            }
}

// ---------------------------------------------------------------------------------------------------------------------
// Test 6: reducción k = 1, 2, 3 y 4 (§6), invariante en arcsec.

double reduce_px(double p, int k) { return (p + 0.5) / k - 0.5; }

void test_reduction()
{
    const CalibrationSet set = load_config();
    BindOptions base;
    base.reference = "field_stop";
    const BoundCalibration full = bound_ready(set, "ASI585MC", base);
    const SkyOffset s1 = sky_at(full, 2000.0, 1000.0);
    CHECK_NEAR(*s1.dAzCosEl_arcsec, 2.901756, 1e-6);   // ejemplo de §6.2 (oráculo de Python)
    CHECK_NEAR(*s1.dEl_arcsec, 12.056454, 1e-6);

    for (int k = 1; k <= 4; ++k)
    {
        BindOptions o = base;
        o.reduction_k = k;
        const BoundCalibration b = bound_ready(set, "ASI585MC", o);
        CHECK_NEAR(b.model->arcsecPerPixel, 0.0758 * k, 1e-12);
        CHECK_NEAR(b.ref_x_px, reduce_px(1964.5, k), 1e-9);
        CHECK_NEAR(b.ref_y_px, reduce_px(1159.7, k), 1e-9);
        const SkyOffset s = sky_at(b, reduce_px(2000.0, k), reduce_px(1000.0, k));
        CHECK_NEAR(*s.dAzCosEl_arcsec, *s1.dAzCosEl_arcsec, 1e-9);
        CHECK_NEAR(*s.dEl_arcsec, *s1.dEl_arcsec, 1e-9);

        // El centro del sensor se conserva: ((W - 1)/2 + 0,5)/k - 0,5 = (W/k - 1)/2.
        BindOptions c;
        c.reference = "sensor_center";
        c.reduction_k = k;
        const BoundCalibration bc = bound_ready(set, "ASI585MC", c);
        CHECK_NEAR(bc.ref_x_px, (3840.0 / k - 1.0) / 2.0, 1e-9);
        CHECK_NEAR(bc.ref_y_px, (2160.0 / k - 1.0) / 2.0, 1e-9);
    }
    // Con k = 2 la reducción coincide con rawToGrey de dpot.
    BindOptions o2 = base;
    o2.reduction_k = 2;
    const BoundCalibration b2 = bound_ready(set, "ASI585MC", o2);
    CHECK_NEAR(b2.ref_x_px, dpot::detection::rawToGrey(1964.5), 1e-12);
    CHECK_NEAR(b2.ref_y_px, dpot::detection::rawToGrey(1159.7), 1e-12);
}

// ---------------------------------------------------------------------------------------------------------------------
// Test 8: elevación, dAz y cénit (§8, §13).

void test_zenith()
{
    const CalibrationSet set = load_config();
    const BoundCalibration b = bound_ready(set, "ASI585MC");
    const BindOptions opt;
    const double cx = 2000.0, cy = 1000.0;   // dAz·cos El = 6,2061″ (§2.3)
    const double a = *sky_at(b, cx, cy).dAzCosEl_arcsec;
    const auto el = [](double deg, ElevationSource src = ElevationSource::Computed) {
        return std::optional<Elevation>(Elevation{deg * kPi / 180.0, src});
    };

    {   // 45°: la tabla de §2.3.
        const SkyOffset s = to_sky(b, cx, cy, el(45.0), opt);
        CHECK(s.daz_reason == DazReason::None && s.dAz_arcsec.has_value());
        CHECK_NEAR(*s.dAz_arcsec, 8.777, 1e-3);
        CHECK_NEAR(*s.dAz_arcsec, a / std::cos(45.0 * kPi / 180.0), 1e-9);
        CHECK_NEAR(*s.dAzCosEl_arcsec, a, 1e-12);   // la forma del cielo no cambia
    }
    {   // 85° es el umbral y es inclusivo; 85,0001° ya no.
        const SkyOffset at = to_sky(b, cx, cy, el(85.0), opt);
        CHECK(at.daz_reason == DazReason::None);
        CHECK_NEAR(*at.dAz_arcsec, 71.208, 1e-3);
        const SkyOffset over = to_sky(b, cx, cy, el(85.0001), opt);
        CHECK(over.daz_reason == DazReason::NearZenith && !over.dAz_arcsec.has_value());
        CHECK(over.dAzCosEl_arcsec.has_value() && over.dEl_arcsec.has_value());   // el cielo se sigue publicando
    }
    {   // Sin elevación: solo el cielo.
        const SkyOffset s = to_sky(b, cx, cy, std::nullopt, opt);
        CHECK(s.daz_reason == DazReason::ElevationUnavailable && !s.dAz_arcsec.has_value());
        CHECK(s.dAzCosEl_arcsec.has_value() && s.dEl_arcsec.has_value());
        CHECK(!s.elevation_source.has_value());
    }
    {   // El origen de la elevación se marca.
        const SkyOffset m = to_sky(b, cx, cy, el(45.0, ElevationSource::Manual), opt);
        CHECK(m.elevation_source && *m.elevation_source == ElevationSource::Manual);
        const SkyOffset e = to_sky(b, cx, cy, el(45.0, ElevationSource::Encoder), opt);
        CHECK(e.dAz_arcsec.has_value() && e.elevation_source && *e.elevation_source == ElevationSource::Encoder);
        const SkyOffset c = to_sky(b, cx, cy, el(45.0, ElevationSource::Computed), opt);
        CHECK(c.elevation_source && *c.elevation_source == ElevationSource::Computed);
    }
    {   // El umbral de BindOptions se respeta.
        BindOptions low;
        low.max_elevation_for_daz_deg = 60.0;
        CHECK(to_sky(b, cx, cy, el(45.0), low).daz_reason == DazReason::None);
        CHECK(to_sky(b, cx, cy, el(70.0), low).daz_reason == DazReason::NearZenith);
        BindOptions high;
        high.max_elevation_for_daz_deg = 90.0;
        const SkyOffset s = to_sky(b, cx, cy, el(89.5), high);
        CHECK(s.daz_reason == DazReason::None);
        CHECK_NEAR(*s.dAz_arcsec, 711.180, 1e-3);   // tabla de §2.3
    }
    {   // RASA a 45°: dAzCosEl del oráculo de Python con la escala del JSON (725,279364″) entre cos 45°.
        const BoundCalibration r = bound_ready(set, "ASI2600MM");
        const SkyOffset s = to_sky(r, 3500.0, 2000.0, el(45.0), opt);
        CHECK_NEAR(*s.dAzCosEl_arcsec, 725.279364, 1e-5);
        CHECK_NEAR(*s.dAz_arcsec, 725.279364 / std::cos(45.0 * kPi / 180.0), 1e-4);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Test 12: robustez.

void test_robustness()
{
    const BoundCalibration b = bound_ready(load_config(), "ASI585MC");
    const BindOptions opt;
    const std::optional<Elevation> el45 = Elevation{45.0 * kPi / 180.0, ElevationSource::Manual};

    for (const double bad : {kNaN, kInf, -kInf})
    {
        for (const auto& xy : {std::pair<double, double>{bad, 1000.0}, std::pair<double, double>{2000.0, bad}})
        {
            const SkyOffset s = to_sky(b, xy.first, xy.second, el45, opt);
            CHECK(!s.dAzCosEl_arcsec && !s.dEl_arcsec && !s.dAz_arcsec);
            CHECK(s.daz_reason == DazReason::InvalidInput);
            const Deviation d = to_deviation(b, xy.first, xy.second, el45, opt);
            CHECK(!d.sky.has_value());
            CHECK(d.reference_used == "sensor_center");
        }
    }

    // Elevación fuera de [0°, 90°] o no finita: ElevationUnavailable, y el cielo se publica.
    for (const double rad : {-0.1, 2.0, kNaN, kInf, -kInf})
    {
        const SkyOffset s = to_sky(b, 2000.0, 1000.0, Elevation{rad, ElevationSource::Computed}, opt);
        CHECK(s.daz_reason == DazReason::ElevationUnavailable);
        CHECK(!s.dAz_arcsec && s.dAzCosEl_arcsec && s.dEl_arcsec);
    }
    // Umbral no finito: se usa el valor por defecto (SUPUESTO), sin lanzar.
    BindOptions weird;
    weird.max_elevation_for_daz_deg = kNaN;
    CHECK(to_sky(b, 2000.0, 1000.0, Elevation{80.0 * kPi / 180.0, ElevationSource::Manual}, weird).daz_reason ==
          DazReason::None);

    // Sin modelo no hay arcsec, tampoco con un centroide válido.
    const BoundCalibration none;
    const SkyOffset w = to_sky(none, 1.0, 2.0, el45, opt);
    CHECK(!w.dAzCosEl_arcsec && w.daz_reason == DazReason::CalibrationWithheld);

    // to_deviation: píxeles respecto a la referencia, y cielo si hay modelo.
    const Deviation d = to_deviation(b, 2000.0, 1000.0, std::nullopt, opt);
    CHECK_NEAR(d.dx_px, 2000.0 - 1919.5, 1e-12);
    CHECK_NEAR(d.dy_px, 1000.0 - 1079.5, 1e-12);
    CHECK(d.sky.has_value() && d.sky->dAzCosEl_arcsec.has_value());
    CHECK(d.reference_used == "sensor_center" && !d.reference_requested.has_value());
}

}   // namespace

int main()
{
    test_oracle_dpot();
    test_table_2_3();
    test_matar();
    test_round_trip();
    test_reduction();
    test_zenith();
    test_robustness();
    std::puts("UT_CalibrationSky: OK");
    return 0;
}
