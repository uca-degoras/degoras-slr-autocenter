// Enlace de la calibración con la serie (docs/diseno/calibracion.md §14, tests 5, 7, 9 y 14, más los casos de §12 y
// §13 que no cubren esos). Las calibraciones salen de config/calibration.json.

// C++ INCLUDES
#include <algorithm>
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

using namespace degoras::calibration;
using frame_source::FlipMode;
using frame_source::PixelFormat;
using frame_source::SeriesInfo;
using json = nlohmann::json;

namespace
{

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

SeriesInfo full_series(const std::string& id)
{
    SeriesInfo s;
    s.camera_id = id;
    if (id == "ASI585MC")
    {
        s.width = 3840;
        s.height = 2160;
        s.sensor_pattern = PixelFormat::BayerRGGB;
        s.acquisition_flip = FlipMode::None;
    }
    else
    {
        s.width = 6248;
        s.height = 4176;
        s.sensor_pattern = PixelFormat::Mono;
        s.acquisition_flip = FlipMode::Horizontal;
    }
    return s;
}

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

SkyOffset sky_at(const BoundCalibration& b, double x, double y)
{
    const SkyOffset s = to_sky(b, x, y, std::nullopt, BindOptions{});
    CHECK(s.dAzCosEl_arcsec.has_value() && s.dEl_arcsec.has_value());
    return s;
}

bool has_reason(const BoundCalibration& b, const std::string& part)
{
    return std::any_of(b.reasons.begin(), b.reasons.end(),
                       [&](const std::string& r) { return r.find(part) != std::string::npos; });
}

/// Estado sin modelo: no hay arcsec, ni con un centroide válido ni en to_deviation.
void check_withheld(const BoundCalibration& b)
{
    CHECK(!b.model.has_value());
    CHECK(!b.reasons.empty());
    const SkyOffset s = to_sky(b, 100.0, 100.0, std::nullopt, BindOptions{});
    CHECK(!s.dAzCosEl_arcsec && !s.dEl_arcsec && !s.dAz_arcsec);
    CHECK(s.daz_reason == DazReason::CalibrationWithheld);
    const Deviation d = to_deviation(b, 100.0, 100.0, std::nullopt, BindOptions{});
    CHECK(!d.sky.has_value());
    CHECK_NEAR(d.dx_px, 100.0 - b.ref_x_px, 1e-12);   // los píxeles se publican siempre
    CHECK_NEAR(d.dy_px, 100.0 - b.ref_y_px, 1e-12);
}

// ---------------------------------------------------------------------------------------------------------------------
// Test 5: recorte.

void test_crop()
{
    const CalibrationSet set = load_config();
    const BindOptions opt;
    const BoundCalibration full = bind(set, full_series("ASI585MC"), opt);
    CHECK(full.state == CalibrationState::Ready && full.warnings.empty());

    // El mismo objeto con un recorte (StartX, StartY) y las coordenadas desplazadas da el mismo desvío.
    SeriesInfo crop = full_series("ASI585MC");
    crop.roi_start_x = 100;
    crop.roi_start_y = 50;
    crop.width = 1000;
    crop.height = 800;
    const BoundCalibration c = bind(set, crop, opt);
    CHECK(c.state == CalibrationState::Ready);
    CHECK_NEAR(c.ref_x_px, 1919.5 - 100.0, 1e-12);   // sensor_center llevado al fotograma (§5.1)
    CHECK_NEAR(c.ref_y_px, 1079.5 - 50.0, 1e-12);
    // El centro del sensor queda fuera de un recorte de 1000x800 con origen (100, 50): aviso, y se usa.
    CHECK(!c.warnings.empty());

    for (const auto& p : {std::pair<double, double>{1900.0, 950.0}, std::pair<double, double>{1700.0, 1000.0}})
    {
        const SkyOffset a = sky_at(full, p.first, p.second);
        const SkyOffset b = sky_at(c, p.first - 100.0, p.second - 50.0);
        CHECK_NEAR(*a.dAzCosEl_arcsec, *b.dAzCosEl_arcsec, 1e-9);
        CHECK_NEAR(*a.dEl_arcsec, *b.dEl_arcsec, 1e-9);
    }

    // Un punto que cae dentro del recorte no avisa; uno que cae fuera, sí.
    SeriesInfo inside = full_series("ASI585MC");
    inside.roi_start_x = 1000;
    inside.roi_start_y = 500;
    inside.width = 1500;
    inside.height = 1000;
    BindOptions stop;
    stop.reference = "field_stop";
    const BoundCalibration in = bind(set, inside, stop);
    CHECK(in.state == CalibrationState::Ready && in.warnings.empty());
    CHECK_NEAR(in.ref_x_px, 1964.5 - 1000.0, 1e-12);
    CHECK_NEAR(in.ref_y_px, 1159.7 - 500.0, 1e-12);
    const BoundCalibration out = bind(set, crop, stop);
    CHECK(out.state == CalibrationState::Ready);   // un punto fuera no es un error (§5.1)
    CHECK(out.warnings.size() == 1 && out.warnings[0].find("field_stop") != std::string::npos);
    CHECK(out.model.has_value());
}

// ---------------------------------------------------------------------------------------------------------------------
// Test 7: volteo.

void test_flip()
{
    const CalibrationSet set = load_config();
    BindOptions opt;

    // Con el volteo esperado (horizontal en la RASA): Ready.
    CHECK(bind(set, full_series("ASI2600MM"), opt).state == CalibrationState::Ready);

    // Otro volteo: Mismatch y arcsec ausentes.
    SeriesInfo flipped = full_series("ASI2600MM");
    flipped.acquisition_flip = FlipMode::None;
    const BoundCalibration m = bind(set, flipped, opt);
    CHECK(m.state == CalibrationState::Mismatch);
    CHECK(has_reason(m, "volteo"));
    check_withheld(m);

    // Con accept_mismatch: MismatchAccepted y arcsec presentes.
    opt.accept_mismatch = true;
    const BoundCalibration acc = bind(set, flipped, opt);
    CHECK(acc.state == CalibrationState::MismatchAccepted);
    CHECK(acc.model.has_value());
    CHECK(to_deviation(acc, 3500.0, 2000.0, std::nullopt, opt).sky.has_value());
    CHECK(!acc.reasons.empty());   // el motivo no se pierde

    // Recorte con volteo horizontal (RASA): arcsec retenidos (§5.2).
    SeriesInfo crop = full_series("ASI2600MM");
    crop.roi_start_x = 100;
    crop.roi_start_y = 100;
    crop.width = 1000;
    crop.height = 1000;
    const BoundCalibration c = bind(set, crop, BindOptions{});
    CHECK(c.state == CalibrationState::Mismatch);
    CHECK(has_reason(c, "StartX/StartY"));
    check_withheld(c);
    // El mismo recorte en la SFEL (volteo none) sí se publica.
    SeriesInfo sfel_crop = crop;
    sfel_crop.camera_id = "ASI585MC";
    sfel_crop.sensor_pattern = PixelFormat::BayerRGGB;
    sfel_crop.acquisition_flip = FlipMode::None;
    CHECK(bind(set, sfel_crop, BindOptions{}).state == CalibrationState::Ready);
}

// ---------------------------------------------------------------------------------------------------------------------
// Test 9: calibración ausente o incoherente (§12) y opciones imposibles (§13).

void test_missing_and_mismatch()
{
    const CalibrationSet set = load_config();
    const BindOptions opt;

    {   // camera_id inexistente: Missing, solo píxeles, respecto a frame_center.
        SeriesInfo s = full_series("ASI585MC");
        s.camera_id = "ASI9999";
        const BoundCalibration b = bind(set, s, opt);
        CHECK(b.state == CalibrationState::Missing);
        CHECK(b.reference_name == "frame_center");
        CHECK(b.reference_origin == ReferenceOrigin::Derived);
        CHECK_NEAR(b.ref_x_px, 1919.5, 1e-12);
        CHECK_NEAR(b.ref_y_px, 1079.5, 1e-12);
        check_withheld(b);
        // Un punto manual sí se puede usar sin calibración (es del fotograma).
        BindOptions manual;
        manual.manual_reference = std::pair<double, double>{10.0, 20.0};
        const BoundCalibration bm = bind(set, s, manual);
        CHECK(bm.state == CalibrationState::Missing && bm.reference_name == "manual");
        CHECK_NEAR(bm.ref_x_px, 10.0, 1e-12);
        // Un punto con nombre no se puede resolver: se avisa y se usa frame_center.
        // Un punto manual no finito: aviso y frame_center.
        BindOptions bad;
        bad.manual_reference = std::pair<double, double>{kNaN, 1.0};
        const BoundCalibration bb = bind(set, s, bad);
        CHECK(bb.state == CalibrationState::Missing && bb.reference_name == "frame_center");
        CHECK(std::any_of(bb.warnings.begin(), bb.warnings.end(), [](const std::string& w) {
            return w.find("el punto manual no es finito: se usa frame_center") != std::string::npos;
        }));
        BindOptions named;
        named.reference = "field_stop";
        const BoundCalibration bn = bind(set, s, named);
        CHECK(bn.reference_name == "frame_center" && !bn.warnings.empty());
    }
    {   // ASI585MC con una imagen de 6248 x 4176 (el factor ~25): Mismatch.
        SeriesInfo s = full_series("ASI585MC");
        s.width = 6248;
        s.height = 4176;
        const BoundCalibration b = bind(set, s, opt);
        CHECK(b.state == CalibrationState::Mismatch);
        CHECK(has_reason(b, "no cabe en el sensor"));
        CHECK(b.reference_name == "frame_center");   // el sensor_center no se puede llevar a este fotograma
        check_withheld(b);
    }
    {   // Un recorte que no cabe: Mismatch.
        SeriesInfo s = full_series("ASI2600MM");
        s.roi_start_x = 6000;
        s.width = 1000;
        s.height = 1000;
        const BoundCalibration b = bind(set, s, opt);
        CHECK(b.state == CalibrationState::Mismatch);
        CHECK(has_reason(b, "no cabe en el sensor"));
        check_withheld(b);
    }
    {   // bin distinto de 1.
        SeriesInfo s = full_series("ASI585MC");
        s.bin = 2;
        const BoundCalibration b = bind(set, s, opt);
        CHECK(b.state == CalibrationState::Mismatch && has_reason(b, "bin"));
        check_withheld(b);
    }
    {   // Imagen en color con una cámara monocroma, y al revés.
        SeriesInfo color = full_series("ASI2600MM");
        color.sensor_pattern = PixelFormat::BayerRGGB;
        const BoundCalibration a = bind(set, color, opt);
        CHECK(a.state == CalibrationState::Mismatch && has_reason(a, "color"));
        SeriesInfo mono = full_series("ASI585MC");
        mono.sensor_pattern = PixelFormat::Mono;
        const BoundCalibration b = bind(set, mono, opt);
        CHECK(b.state == CalibrationState::Mismatch && has_reason(b, "monocroma"));
    }
    {   // Varios desajustes a la vez: se informan todos.
        SeriesInfo s = full_series("ASI585MC");
        s.bin = 2;
        s.acquisition_flip = FlipMode::Horizontal;
        const BoundCalibration b = bind(set, s, opt);
        CHECK(b.state == CalibrationState::Mismatch && b.reasons.size() == 2);
    }
    {   // reduction_k < 1: error de configuración; accept_mismatch no lo salva.
        for (const int k : {0, -3})
        {
            BindOptions o;
            o.reduction_k = k;
            o.accept_mismatch = true;
            const BoundCalibration b = bind(set, full_series("ASI585MC"), o);
            CHECK(b.state == CalibrationState::InvalidOptions);
            CHECK(has_reason(b, "reduction_k"));
            check_withheld(b);
        }
    }
    {   // accept_mismatch tampoco salva un camera_id sin calibración.
        SeriesInfo s = full_series("ASI585MC");
        s.camera_id = "ASI9999";
        BindOptions o;
        o.accept_mismatch = true;
        CHECK(bind(set, s, o).state == CalibrationState::Missing);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Test 14: referencia y sesión.

void test_reference()
{
    const CalibrationSet set = load_config();
    const SeriesInfo sfel = full_series("ASI585MC");

    {   // Por defecto: sensor_center, derivado.
        const BoundCalibration b = bind(set, sfel, BindOptions{});
        CHECK(b.state == CalibrationState::Ready);
        CHECK(b.reference_name == "sensor_center" && b.reference_origin == ReferenceOrigin::Derived);
        CHECK(b.reference_status == ParamStatus::Confirmed);
        CHECK(b.provisional);   // validity: provisional
    }
    {   // receiver_axis: supuesto, usable, en el centro del sensor.
        BindOptions o;
        o.reference = "receiver_axis";
        const BoundCalibration b = bind(set, sfel, o);
        CHECK(b.state == CalibrationState::Ready);
        CHECK(b.reference_name == "receiver_axis");
        CHECK(b.reference_status == ParamStatus::Assumed);
        CHECK(b.reference_origin == ReferenceOrigin::Json);
        CHECK_NEAR(b.ref_x_px, 1919.5, 1e-12);
        CHECK_NEAR(b.ref_y_px, 1079.5, 1e-12);
    }
    {   // field_stop sin medida de sesión: el valor de partida del JSON.
        BindOptions o;
        o.reference = "field_stop";
        const BoundCalibration b = bind(set, sfel, o);
        CHECK(b.reference_origin == ReferenceOrigin::Json && b.reference_status == ParamStatus::Measured);
        CHECK_NEAR(b.ref_x_px, 1964.5, 1e-12);
        CHECK_NEAR(b.ref_y_px, 1159.7, 1e-12);
        // Con medida de sesión: manda, con sus coordenadas, y marca Session.
        o.session_field_stop = BindOptions::FieldStop{1970.25, 1160.5, 480.0};
        const BoundCalibration s = bind(set, sfel, o);
        CHECK(s.state == CalibrationState::Ready);
        CHECK(s.reference_origin == ReferenceOrigin::Session && s.reference_name == "field_stop");
        CHECK_NEAR(s.ref_x_px, 1970.25, 1e-12);
        CHECK_NEAR(s.ref_y_px, 1160.5, 1e-12);
        // La medida de sesión del diafragma no afecta a otras referencias.
        BindOptions c;
        c.session_field_stop = o.session_field_stop;
        CHECK(bind(set, sfel, c).reference_origin == ReferenceOrigin::Derived);
    }
    {   // Punto manual: está en píxeles del fotograma tal como llegan los centroides, y no se reduce otra vez.
        BindOptions o;
        o.manual_reference = std::pair<double, double>{12.5, 7.25};
        o.reduction_k = 2;
        const BoundCalibration b = bind(set, sfel, o);
        CHECK(b.state == CalibrationState::Ready && b.reference_name == "manual");
        CHECK(b.reference_origin == ReferenceOrigin::Manual);
        CHECK_NEAR(b.ref_x_px, 12.5, 1e-12);
        CHECK_NEAR(b.ref_y_px, 7.25, 1e-12);
        o.manual_reference = std::pair<double, double>{kNaN, 1.0};
        const BoundCalibration nan = bind(set, sfel, o);
        CHECK(nan.state == CalibrationState::ReferenceUnusable);
        CHECK(nan.reference_requested && *nan.reference_requested == "manual");
        CHECK(nan.reference_name == "frame_center");
    }
    {   // frame_center, derivado del fotograma recortado.
        SeriesInfo crop = sfel;
        crop.roi_start_x = 100;
        crop.width = 1001;
        crop.height = 801;
        BindOptions o;
        o.reference = "frame_center";
        const BoundCalibration b = bind(set, crop, o);
        CHECK(b.state == CalibrationState::Ready && b.reference_name == "frame_center");
        CHECK_NEAR(b.ref_x_px, 500.0, 1e-12);
        CHECK_NEAR(b.ref_y_px, 400.0, 1e-12);
    }
    {   // Un punto inexistente es ReferenceUnusable; la pedida se informa y se mide respecto a frame_center.
        BindOptions o;
        o.reference = "no_existe";
        o.accept_mismatch = true;   // tampoco lo salva
        const BoundCalibration b = bind(set, sfel, o);
        CHECK(b.state == CalibrationState::ReferenceUnusable);
        CHECK(b.reference_requested && *b.reference_requested == "no_existe");
        CHECK(b.reference_name == "frame_center" && b.reference_origin == ReferenceOrigin::Derived);
        CHECK_NEAR(b.ref_x_px, 1919.5, 1e-12);
        CHECK_NEAR(b.ref_y_px, 1079.5, 1e-12);
        check_withheld(b);
        const Deviation d = to_deviation(b, 100.0, 100.0, std::nullopt, o);
        CHECK(d.reference_used == "frame_center" && d.reference_requested == "no_existe");
        // Con un recorte, frame_center es el centro del fotograma recortado (no el del sensor); siempre frame_center.
        SeriesInfo crop = sfel;
        crop.roi_start_x = 1000;
        crop.roi_start_y = 500;
        crop.width = 1500;
        crop.height = 1000;
        const BoundCalibration bc = bind(set, crop, o);
        CHECK(bc.state == CalibrationState::ReferenceUnusable && bc.reference_name == "frame_center");
        CHECK_NEAR(bc.ref_x_px, (1500.0 - 1.0) / 2.0, 1e-12);
        CHECK_NEAR(bc.ref_y_px, (1000.0 - 1.0) / 2.0, 1e-12);
        SeriesInfo big = sfel;
        big.width = 6248;
        big.height = 4176;
        const BoundCalibration bb = bind(set, big, o);
        CHECK(bb.state == CalibrationState::ReferenceUnusable && bb.reference_name == "frame_center");
        CHECK_NEAR(bb.ref_x_px, 3123.5, 1e-12);
    }
    {   // Un punto unknown, igual.
        const CalibrationSet unknown = load_config([](json& j) {
            j["cameras"]["ASI585MC"]["reference_points"]["field_stop"] = {{"status", "unknown"}, {"source", "sin medir"}};
        });
        BindOptions o;
        o.reference = "field_stop";
        const BoundCalibration b = bind(unknown, sfel, o);
        CHECK(b.state == CalibrationState::ReferenceUnusable);
        CHECK(has_reason(b, "unknown"));
        CHECK(!b.model.has_value());
        CHECK(b.reference_requested && *b.reference_requested == "field_stop");
        CHECK(b.reference_name == "frame_center");
        CHECK_NEAR(b.ref_x_px, 1919.5, 1e-12);
        CHECK_NEAR(b.ref_y_px, 1079.5, 1e-12);
    }
    {   // validity final: provisional = false.
        const CalibrationSet final_set =
            load_config([](json& j) { j["cameras"]["ASI585MC"]["validity"]["status"] = "final"; });
        CHECK(!bind(final_set, sfel, BindOptions{}).provisional);
        // Sin validity la calibración es provisional (solo "final" la hace definitiva).
        const CalibrationSet no_validity = load_config([](json& j) { j["cameras"]["ASI585MC"].erase("validity"); });
        CHECK(bind(no_validity, sfel, BindOptions{}).provisional);
    }
    {   // El offset del C-SPAD aún no se aplica (parte C): con offset distinto de cero y receiver_axis, aviso.
        const CalibrationSet off = load_config([](json& j) {
            j["cameras"]["ASI585MC"]["cspad"]["offset_arcsec"]["daz_cos_el"] = 5.0;
        });
        BindOptions o;
        o.reference = "receiver_axis";
        const BoundCalibration b = bind(off, sfel, o);
        CHECK(b.state == CalibrationState::Ready && !b.warnings.empty());
    }
}

}   // namespace

int main()
{
    test_crop();
    test_flip();
    test_missing_and_mismatch();
    test_reference();
    std::puts("UT_CalibrationBind: OK");
    return 0;
}
