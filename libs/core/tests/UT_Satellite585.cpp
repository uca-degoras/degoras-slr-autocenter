// Detector de la 585MC (SatelliteDetector con mosaico Bayer) contra el prototipo de Python, fotograma a fotograma, con
// los valores de tests/data/satelite/detector_585.json (generar_referencias_cpp.py), y lo que el prototipo no cubre:
// las otras tres fases del mosaico, el reinicio y las imágenes degeneradas.
//
// Tolerancias contra el prototipo:
//   - decisión, saturación, aciertos y pertenencia al haz: iguales;
//   - posición: 0,05 px, la que fija la tarea;
//   - SNR: 0,1 %, la misma que las manchas de UT_SatelliteImageOps. Es un máximo suavizado entre un ruido, y los dos
//     arrastran el redondeo de float32 del fondo interpolado y de la división por el ruido de cada zona;
//   - color del láser: 1e-4. El ajuste se resuelve en doble precisión en los dos lados; queda el redondeo de float32 de
//     sus entradas y los 6 decimales del JSON.

// C++ INCLUDES
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// PROJECT INCLUDES
#include "check.h"
#include "degoras/core/satellite_detector.hpp"
#include "satellite_scene.hpp"

using namespace degoras;
using frame_source::PixelFormat;
using satellite_test::json;

namespace
{

const std::string kReference = "tests/data/satelite/detector_585.json";

/// Fotograma a partir de una imagen de valores enteros de 0 a 255. Con `bits` = 16, los mismos niveles en 16 bits.
frame_source::Frame make_frame(const cv::Mat& img, PixelFormat format = PixelFormat::BayerRGGB, int bits = 8)
{
    frame_source::Frame f;
    f.pixel_format = format;
    f.bits_per_sample = bits;
    f.white_level = bits == 8 ? 255 : 65535;
    f.image.width = img.cols;
    f.image.height = img.rows;
    f.image.bitDepth = bits;
    f.image.px.reserve(img.total());
    for (int y = 0; y < img.rows; ++y)
        for (int x = 0; x < img.cols; ++x)
            f.image.px.push_back(static_cast<std::uint16_t>(img.at<float>(y, x) * 257.0F));
    return f;
}

const json& find_series(const json& ref, const char* name)
{
    for (const json& s : ref["series"])
        if (s["nombre"] == name) return s;
    std::fprintf(stderr, "falta la serie %s\n", name);
    std::exit(1);
}

void check_frame(const core::DetectionOutcome& out, const core::SatelliteDiagnostics& d, const json& want)
{
    const bool chosen = !want["snr"].is_null();         // el prototipo eligió una mancha
    CHECK(out.found == want["candidata"].get<bool>());
    CHECK((d.hits > 0) == chosen);
    CHECK(d.gate_confirmed == (want["estado"] == "siguiendo"));
    CHECK(d.doubtful == want["dudoso"].get<bool>());
    CHECK(d.in_beam == want["en_haz"].get<bool>());
    CHECK(!out.global_change && !out.blur && !out.beam && !out.fwhm_px && out.stars.empty());
    if (chosen) CHECK_NEAR(d.snr, want["snr"].get<double>(), 1e-3 * want["snr"].get<double>());
    CHECK(d.laser_colour.has_value() == want.contains("color_laser"));
    if (d.laser_colour)
    {
        CHECK_NEAR(d.laser_colour->first, want["color_laser"][0].get<double>(), 1e-4);
        CHECK_NEAR(d.laser_colour->second, want["color_laser"][1].get<double>(), 1e-4);
    }
    CHECK(out.peak_adu.has_value() == out.found);
    if (!out.found) return;
    CHECK_NEAR(out.x_px, want["xy"][0].get<double>(), 0.05);
    CHECK_NEAR(out.y_px, want["xy"][1].get<double>(), 0.05);
    CHECK(out.saturated == want["saturado"].get<bool>());
}

/// Las series del prototipo, en 8 bits y con los mismos niveles en 16.
void test_reference(const json& ref)
{
    for (const json& series : ref["series"])
    {
        std::vector<cv::Mat> images;
        for (std::size_t i = 0; i < series["fotogramas"].size(); ++i)
            images.push_back(satellite_test::draw_frame(series, i));
        for (const int bits : {8, 16})
        {
            std::printf("%s (%d bits)\n", series["nombre"].get<std::string>().c_str(), bits);
            core::SatelliteDetector detector;
            for (std::size_t i = 0; i < images.size(); ++i)
            {
                const frame_source::Frame frame = make_frame(images[i], PixelFormat::BayerRGGB, bits);
                const core::DetectionOutcome out = detector.detect(frame, {});
                check_frame(out, detector.diagnostics(), series["fotogramas"][i]["esperado"]);
                if (!out.found) continue;
                // Pico: el máximo de 5 × 5 en la imagen en bruto, calculado aquí aparte.
                std::uint16_t top = 0;
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx)
                        top = std::max(top, frame.image.at(static_cast<int>(std::nearbyint(out.x_px)) + dx,
                                                           static_cast<int>(std::nearbyint(out.y_px)) + dy));
                CHECK(*out.peak_adu == top);
            }
        }
    }
}

/// Las cuatro fases del mosaico. Solo RGGB tiene referencia de Python; aquí se exige la posición verdadera de la
/// escena, a menos de 1 px, y que el error medio no dependa de la fase: un medio píxel mal puesto lo movería 0,5 px o
/// más.
void test_phases(const json& ref)
{
    const std::pair<const char*, PixelFormat> phases[] = {
        {"RGGB", PixelFormat::BayerRGGB}, {"GRBG", PixelFormat::BayerGRBG},
        {"GBRG", PixelFormat::BayerGBRG}, {"BGGR", PixelFormat::BayerBGGR}};
    for (const char* name : {"sin_haz", "haz_lejos", "haz_dentro", "haz_punta"})
        for (const auto& [mosaic, format] : phases)
        {
            json series = find_series(ref, name);
            series["comun"]["mosaico"] = mosaic;
            core::SatelliteDetector detector;
            double sum_x = 0.0;
            double sum_y = 0.0;
            int found = 0;
            for (std::size_t i = 0; i < series["fotogramas"].size(); ++i)
            {
                const auto out = detector.detect(make_frame(satellite_test::draw_frame(series, i), format), {});
                CHECK(out.found == (i >= 2));
                if (!out.found) continue;
                CHECK(detector.diagnostics().in_beam == series["fotogramas"][i]["esperado"]["en_haz"].get<bool>());
                const json& truth = series["fotogramas"][i]["fuentes"][0];
                const double ex = out.x_px - truth[0].get<double>();
                const double ey = out.y_px - truth[1].get<double>();
                CHECK(std::hypot(ex, ey) <= 1.0);
                sum_x += ex;
                sum_y += ey;
                ++found;
            }
            std::printf("fase %s, %s: error medio (%+.3f, %+.3f) px\n", mosaic, name, sum_x / found, sum_y / found);
            CHECK(std::hypot(sum_x / found, sum_y / found) <= 0.25);
        }
}

/// `reset` olvida la ventana, la puerta y los aciertos: la serie repetida da exactamente lo mismo que la primera vez.
void test_reset(const json& ref)
{
    const json& series = find_series(ref, "haz_lejos");
    std::vector<frame_source::Frame> frames;
    for (std::size_t i = 0; i < series["fotogramas"].size(); ++i)
        frames.push_back(make_frame(satellite_test::draw_frame(series, i)));
    core::SatelliteDetector detector;
    std::vector<core::DetectionOutcome> first;
    for (const auto& f : frames) first.push_back(detector.detect(f, {}));
    CHECK(detector.diagnostics().hits == 5);
    detector.reset();
    CHECK(detector.diagnostics().hits == 0 && !detector.diagnostics().laser_colour);
    for (std::size_t i = 0; i < frames.size(); ++i)
    {
        const auto out = detector.detect(frames[i], {});
        CHECK(out.found == first[i].found && out.x_px == first[i].x_px && out.y_px == first[i].y_px);
        CHECK(detector.diagnostics().hits == (i < 2 ? 0 : static_cast<int>(i) - 1));
    }
}

/// Configuración: sin estimar el color se usa el configurado, y `search_px` decide entre dos objetos.
void test_config(const json& ref)
{
    core::SatelliteConfig fixed;
    fixed.mc585.estimate_laser_colour = false;
    fixed.mc585.laser_colour = {0.12, 0.22};
    core::SatelliteDetector detector(fixed);
    const json& series = find_series(ref, "haz_lejos");
    for (std::size_t i = 0; i < 3; ++i) (void)detector.detect(make_frame(satellite_test::draw_frame(series, i)), {});
    CHECK(detector.diagnostics().laser_colour == (std::pair{0.12, 0.22}));

    json scene = find_series(ref, "sin_haz")["comun"];
    scene["fuentes"] = json::parse("[[500.0, 450.0, 60.0, 15.0, 15.0], [800.0, 600.0, 60.0, 15.0, 15.0]]");
    const frame_source::Frame frame = make_frame(satellite_test::draw_scene(scene));
    for (const auto& [x, y] : {std::pair{500.0, 450.0}, std::pair{800.0, 600.0}})
    {
        core::SatelliteConfig config;
        config.mc585.search_px = {x + 40.0, y - 40.0};
        core::SatelliteDetector chooser(config);
        core::DetectionOutcome out;
        for (int i = 0; i < 3; ++i) out = chooser.detect(frame, {});
        CHECK(out.found && std::hypot(out.x_px - x, out.y_px - y) <= 1.0);
    }
}

/// Imágenes sin nada que medir o de tamaños raros: «sin candidata», sin excepciones.
void test_degenerate()
{
    for (const auto& [w, h] : {std::pair{1, 1}, std::pair{2, 1}, std::pair{8, 8}, std::pair{9, 17}, std::pair{64, 8},
                               std::pair{333, 257}, std::pair{1280, 960}})
        for (const float level : {0.0F, 20.0F, 255.0F})
            for (const PixelFormat format : {PixelFormat::BayerRGGB, PixelFormat::BayerGBRG})
            {
                core::SatelliteDetector detector;
                const auto frame = make_frame(cv::Mat(h, w, CV_32FC1, cv::Scalar(level)), format);
                for (int i = 0; i < 4; ++i) CHECK(!detector.detect(frame, {}).found);
            }
}

/// Un tamaño impar se trata como el par inmediatamente inferior.
void test_odd_size(const json& ref)
{
    json scene = find_series(ref, "sin_haz")["comun"];
    scene["fuentes"] = json::parse("[[600.3, 470.6, 60.0, 15.0, 15.0]]");
    scene["ancho"] = 1283;
    scene["alto"] = 965;
    const cv::Mat odd = satellite_test::draw_scene(scene);
    core::SatelliteDetector a;
    core::SatelliteDetector b;
    core::DetectionOutcome from_odd;
    core::DetectionOutcome from_even;
    for (int i = 0; i < 3; ++i)
    {
        from_odd = a.detect(make_frame(odd), {});
        from_even = b.detect(make_frame(odd(cv::Rect(0, 0, 1282, 964)).clone()), {});
    }
    CHECK(from_odd.found && std::hypot(from_odd.x_px - 600.3, from_odd.y_px - 470.6) <= 1.0);
    CHECK(from_odd.x_px == from_even.x_px && from_odd.y_px == from_even.y_px);
}

}   // namespace

int main()
{
    const json ref = satellite_test::load_json(kReference);
    test_reference(ref);
    test_phases(ref);
    test_reset(ref);
    test_config(ref);
    test_degenerate();
    test_odd_size(ref);
    std::puts("UT_Satellite585: OK");
    return 0;
}
