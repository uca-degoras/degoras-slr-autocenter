// Detector de satélite de la RASA contra el prototipo (DetectorOrientado de satelite_orientado.py), fotograma a
// fotograma, con las series de tests/data/satelite/detector_rasa.json: sin haz, haz cerca, dentro y en la
// punta, saturado, sin satélite, maniobra, pérdida y readquisición, píxeles calientes y la muestra PNG de 512 x 512.
//
// «Siguiendo» del prototipo es gate_confirmed con candidata. Tolerancias: posición, 0,05 px (las mismas operaciones,
// con el redondeo de float32); movimiento del campo, 0,05 px; SNR, 1 %.

// C++ INCLUDES
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

// PROJECT INCLUDES
#include "check.h"
#include "degoras/core/satellite_detector.hpp"
#include "satellite_scene.hpp"

using namespace degoras;
using satellite_test::json;
namespace fs = frame_source;

namespace
{

constexpr core::ModeContext kSatellite{tracking::Mode::Satellite};
constexpr double kTol = 0.05;

core::SatelliteConfig config_of(const json& series)
{
    core::SatelliteConfig c;
    c.rasa.search_x_px = series["config"]["centro_busqueda"][0].get<double>();
    c.rasa.search_y_px = series["config"]["centro_busqueda"][1].get<double>();
    c.rasa.roi_half_side = series["config"]["semilado_roi"].get<int>();
    c.rasa.search_radius = series["config"]["radio_busqueda"].get<double>();
    c.rasa.hot_pixels = series["calientes"].get<std::vector<std::pair<int, int>>>();
    return c;
}

/// Pasa la serie y cuenta los fotogramas que no coinciden con el prototipo, explicando cada uno. Así, al fallar, se ven
/// todas las discrepancias de una vez.
int compare(const json& series, const core::SatelliteConfig& config, cv::Point roi_start = {}, int bin = 1)
{
    const std::string name = series["nombre"].get<std::string>();
    core::SatelliteDetector detector(config);
    std::shared_ptr<fs::SeriesInfo> info;
    bool manoeuvring = false;
    int bad = 0;
    for (std::size_t i = 0; i < series["fotogramas"].size(); ++i)
    {
        const cv::Mat img = satellite_test::draw_frame(series, i);
        if (!info)
        {
            info = satellite_test::image_series("ASI2600MM", img.size(), fs::PixelFormat::Mono);
            info->roi_start_x = roi_start.x;
            info->roi_start_y = roi_start.y;
            info->bin = bin;
        }
        const core::DetectionOutcome got = detector.detect(*satellite_test::image_frame(img, i, info), kSatellite);
        const core::SatelliteDiagnostics& d = detector.diagnostics();
        const json& want = series["fotogramas"][i]["esperado"];
        const auto check = [&](bool ok, const char* what)
        {
            if (ok)
                return;
            ++bad;
            std::fprintf(stderr, "%s, fotograma %zu: %s. C++: candidata %d (%.3f, %.3f) snr %.2f; Python: %s\n",
                         name.c_str(), i, what, got.found, got.x_px, got.y_px, d.snr,
                         want.dump().substr(0, 230).c_str());
        };

        const bool found = want["candidata"].get<bool>();
        const std::string state = want["estado"].get<std::string>();
        check(got.found == found, "distinta decisión");
        check((got.found && d.gate_confirmed) == (found && state == "siguiendo"), "distinta confirmación");
        check(d.doubtful == want["dudoso"].get<bool>(), "centroide dudoso en solo uno");
        if (got.found && found)
        {
            check(std::fabs(got.x_px - want["xy"][0].get<double>()) <= kTol &&
                      std::fabs(got.y_px - want["xy"][1].get<double>()) <= kTol, "posición");
            check(got.saturated == want["saturado"].get<bool>(), "saturación");
            check(std::fabs(d.snr - want["snr"].get<double>()) <= 0.01 * want["snr"].get<double>(), "SNR");
            // El prototipo no guarda si el objeto está en el haz: se exige donde la escena no deja duda.
            if (want["area_haz"].get<int>() == 0) check(!d.in_beam, "dentro del haz sin haber haz");
            if (name == "haz_dentro") check(d.in_beam, "objeto dentro del haz sin marcar");
        }
        // «inestable» dura lo que tarda en llenarse la ventana; el aviso es solo del fotograma del salto.
        const bool manoeuvre = state == "inestable" && !manoeuvring;
        manoeuvring = state == "inestable";
        check(got.global_change == manoeuvre && d.manoeuvre == manoeuvre, "aviso de maniobra");
        check(d.field_shift.has_value() == !want["campo"].is_null(), "campo medido en solo uno");
        if (d.field_shift && !want["campo"].is_null())
            check(std::hypot(d.field_shift->first - want["campo"][0].get<double>(),
                             d.field_shift->second - want["campo"][1].get<double>()) <= kTol, "movimiento del campo");
    }
    std::printf("%-26s %d diferencias en %zu fotogramas\n", name.c_str(), bad, series["fotogramas"].size());
    return bad;
}

const json& find_series(const json& ref, const char* name)
{
    for (const json& s : ref["series"])
        if (s["nombre"] == name)
            return s;
    std::fprintf(stderr, "no hay serie %s\n", name);
    std::exit(1);
}

}   // namespace

int main()
{
    const json ref = satellite_test::load_json("tests/data/satelite/detector_rasa.json");
    int bad = 0;
    for (const json& series : ref["series"])
        bad += compare(series, config_of(series));

    // El centro de búsqueda y los píxeles calientes van en píxeles del sensor completo: con un recorte que empieza en
    // (2610, 1760), el centro por defecto (3060, 2110) cae en el (450, 350) de estas series.
    std::printf("-- con recorte del sensor\n");
    for (const char* name : {"sin_haz", "caliente"})
    {
        const json& series = find_series(ref, name);
        core::SatelliteConfig c = config_of(series);
        c.rasa.search_x_px = core::RasaSatelliteConfig{}.search_x_px;
        c.rasa.search_y_px = core::RasaSatelliteConfig{}.search_y_px;
        for (auto& [x, y] : c.rasa.hot_pixels)
        {
            x += 2610;
            y += 1760;
        }
        bad += compare(series, c, {2610, 1760});
    }
    // Con binning 2, el píxel (x, y) de la serie está centrado en el (2x + 0,5, 2y + 0,5) del sensor.
    std::printf("-- con binning 2\n");
    for (const char* name : {"sin_haz", "caliente"})
    {
        const json& series = find_series(ref, name);
        core::SatelliteConfig c = config_of(series);
        c.rasa.search_x_px = 2.0 * c.rasa.search_x_px + 0.5;
        c.rasa.search_y_px = 2.0 * c.rasa.search_y_px + 0.5;
        for (auto& [x, y] : c.rasa.hot_pixels)
        {
            x *= 2;
            y *= 2;
        }
        bad += compare(series, c, {}, 2);
    }
    // Si el centro cae fuera de la imagen se usa el de la imagen, que es el que tiene esta serie en Python.
    std::printf("-- con el centro por defecto fuera de la imagen\n");
    bad += compare(find_series(ref, "muestra_entera"), core::SatelliteConfig{});

    CHECK(bad == 0);
    std::printf("UT_SatelliteRasa: OK\n");
    return 0;
}
