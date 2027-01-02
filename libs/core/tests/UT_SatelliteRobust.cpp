// Robustez del detector de satélite, en las dos cámaras: imágenes sin nada que medir, cambio de tamaño y de formato a
// mitad de serie, 16 bits, las cuatro fases Bayer y reset(). Nunca lanza y, si no puede medir, no da candidata.

// C++ INCLUDES
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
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
using Frames = std::vector<std::shared_ptr<const fs::Frame>>;

/// Configuración de las series de detector_rasa.json. La 585MC usa la de por defecto.
core::SatelliteConfig test_config()
{
    core::SatelliteConfig c;
    c.rasa.search_x_px = 450.0;
    c.rasa.search_y_px = 350.0;
    c.rasa.roi_half_side = 250;
    return c;
}

const char* camera_of(fs::PixelFormat format) { return format == fs::PixelFormat::Mono ? "ASI2600MM" : "ASI585MC"; }

Frames frames_of(const std::vector<cv::Mat>& images, fs::PixelFormat format, std::uint64_t first = 0)
{
    Frames out;
    const auto info = satellite_test::image_series(camera_of(format), images.front().size(), format);
    for (const cv::Mat& img : images)
        out.push_back(satellite_test::image_frame(img, first + out.size(), info));
    return out;
}

/// Serie «sin_haz» de una cámara: el satélite se ve en todos los fotogramas desde el tercero.
std::vector<cv::Mat> satellite_images(fs::PixelFormat format)
{
    const bool mono = format == fs::PixelFormat::Mono;
    const json ref = satellite_test::load_json(std::string("tests/data/satelite/detector_") + (mono ? "rasa" : "585") +
                                               ".json");
    for (const json& s : ref["series"])
        if (s["nombre"] == "sin_haz")
        {
            std::vector<cv::Mat> out;
            for (std::size_t i = 0; i < 6; ++i)
                out.push_back(satellite_test::draw_frame(s, i));
            return out;
        }
    std::exit(1);
}

std::vector<core::DetectionOutcome> run(core::SatelliteDetector& detector, const Frames& frames)
{
    std::vector<core::DetectionOutcome> out;
    for (const auto& f : frames)
    {
        out.push_back(detector.detect(*f, kSatellite));
        if (out.back().found)
            CHECK(std::isfinite(out.back().x_px) && std::isfinite(out.back().y_px));
    }
    return out;
}

/// Lo que hace un detector recién creado con la serie «sin_haz»: nada en los dos primeros y candidata después.
void check_fresh_run(const std::vector<core::DetectionOutcome>& out)
{
    CHECK(out.size() == 6);
    for (std::size_t i = 0; i < out.size(); ++i)
        CHECK(out[i].found == (i >= 2));
}

void check_same(const std::vector<core::DetectionOutcome>& a, const std::vector<core::DetectionOutcome>& b)
{
    CHECK(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        CHECK(a[i].found == b[i].found && a[i].saturated == b[i].saturated);
        CHECK(a[i].x_px == b[i].x_px && a[i].y_px == b[i].y_px);
    }
}

void test_nothing_to_measure(fs::PixelFormat format)
{
    for (const cv::Size size : {cv::Size(1, 1), cv::Size(2, 2), cv::Size(7, 5), cv::Size(1, 300), cv::Size(300, 1),
                                cv::Size(40, 30), cv::Size(641, 479)})
        for (const double level : {0.0, 37.0, 255.0})     // negra, constante y toda saturada
        {
            core::SatelliteDetector detector(test_config());
            const std::vector<cv::Mat> images(6, cv::Mat(size, CV_32FC1, cv::Scalar(level)));
            for (const core::DetectionOutcome& o : run(detector, frames_of(images, format)))
                CHECK(!o.found && !o.global_change);
        }

    // Sin píxeles, y con un tamaño que no cuadra con los píxeles que hay.
    const auto info = satellite_test::image_series(camera_of(format), cv::Size(100, 80), format);
    fs::Frame empty;
    empty.series = info;
    empty.pixel_format = format;
    fs::Frame truncated = *satellite_test::image_frame(cv::Mat::zeros(80, 100, CV_32FC1), 0, info);
    truncated.image.px.resize(10);
    fs::Frame orphan = *satellite_test::image_frame(cv::Mat::zeros(80, 100, CV_32FC1), 0, info);
    orphan.series.reset();
    core::SatelliteDetector detector(test_config());
    for (int i = 0; i < 4; ++i)
        for (const fs::Frame* f : {&empty, &truncated, &orphan})
            CHECK(!detector.detect(*f, kSatellite).found);
}

void test_reset(fs::PixelFormat format)
{
    const Frames frames = frames_of(satellite_images(format), format);
    core::SatelliteDetector detector(test_config());
    const auto first = run(detector, frames);
    check_fresh_run(first);
    CHECK(detector.diagnostics().gate_confirmed && detector.diagnostics().hits == 4);
    detector.reset();
    CHECK(!detector.diagnostics().gate_confirmed && detector.diagnostics().hits == 0);
    check_same(run(detector, frames), first);       // sin rastro de la primera pasada
    detector.reset();
    detector.reset();                               // repetirlo no molesta
    check_same(run(detector, frames), first);
}

/// Cambia el tamaño, o la cámara, con el detector enganchado: se comporta como uno nuevo.
void test_change_in_the_middle(fs::PixelFormat format)
{
    const std::vector<cv::Mat> images = satellite_images(format);
    std::vector<cv::Mat> cropped;                   // 40 filas y 60 columnas menos, abajo y a la derecha
    for (const cv::Mat& img : images)
        cropped.push_back(img(cv::Rect(0, 0, img.cols - 60, img.rows - 40)).clone());
    const Frames small = frames_of(cropped, format, 6);
    core::SatelliteDetector fresh(test_config());
    const auto expected = run(fresh, small);
    check_fresh_run(expected);

    core::SatelliteDetector detector(test_config());
    check_fresh_run(run(detector, frames_of(images, format)));
    check_same(run(detector, small), expected);

    const fs::PixelFormat other = format == fs::PixelFormat::Mono ? fs::PixelFormat::BayerRGGB : fs::PixelFormat::Mono;
    check_fresh_run(run(detector, frames_of(satellite_images(other), other, 12)));

    // Un fotograma ilegible en medio no rompe nada: después se vuelve a detectar.
    core::SatelliteDetector broken(test_config());
    const Frames frames = frames_of(images, format);
    (void)run(broken, frames);
    fs::Frame empty;
    empty.series = frames.front()->series;
    empty.pixel_format = format;
    CHECK(!broken.detect(empty, kSatellite).found);
    CHECK(run(broken, frames).back().found);
}

/// Serie nueva con el mismo tamaño y formato: solo cambia `Frame::series`, y basta para empezar de cero.
void test_new_series(fs::PixelFormat format)
{
    const std::vector<cv::Mat> images = satellite_images(format);
    core::SatelliteDetector detector(test_config());
    const auto first = run(detector, frames_of(images, format));
    check_same(run(detector, frames_of(images, format, 6)), first);
    check_fresh_run(first);
}

/// La misma imagen con 16 bits por muestra da lo mismo: cambia la escala, no la luz. Después, el satélite a 65535
/// cuenta como saturado y a 65000, no.
void test_16_bits(fs::PixelFormat format)
{
    const Frames frames = frames_of(satellite_images(format), format);
    const auto wide = [&frames](std::uint16_t top)
    {
        Frames out;
        for (const auto& f : frames)
        {
            auto w = std::make_shared<fs::Frame>(*f);
            auto info = std::make_shared<fs::SeriesInfo>(*f->series);
            info->colour_format = "RAW16";
            w->series = out.empty() ? std::shared_ptr<const fs::SeriesInfo>(info) : out.front()->series;
            w->image.bitDepth = 16;
            w->bits_per_sample = 16;
            w->white_level = 65535;
            if (top != 0)
                for (std::uint16_t& v : w->image.px)    // recorta por arriba: el satélite queda plano a nivel `top`
                    v = v > 50 * 257 ? top : v;
            out.push_back(w);
        }
        return out;
    };
    core::SatelliteDetector a(test_config()), b(test_config()), full(test_config()), below(test_config());
    const auto narrow = run(a, frames);
    check_fresh_run(narrow);
    CHECK(!narrow.back().saturated);
    check_same(run(b, wide(0)), narrow);
    const auto saturated = run(full, wide(65535)), almost = run(below, wide(65000));
    CHECK(saturated.back().found && saturated.back().saturated);
    CHECK(almost.back().found && !almost.back().saturated);
    CHECK(saturated.back().peak_adu && *saturated.back().peak_adu == 65535.0);
}

/// El prototipo solo admite RGGB. Con las otras tres fases se dibuja la misma escena y se compara con la posición
/// verdadera: confundir la fase mezcla los colores y desplaza el centroide.
void test_bayer_phases()
{
    const json ref = satellite_test::load_json("tests/data/satelite/detector_585.json");
    const std::pair<const char*, fs::PixelFormat> phases[] = {{"RGGB", fs::PixelFormat::BayerRGGB},
                                                              {"GRBG", fs::PixelFormat::BayerGRBG},
                                                              {"GBRG", fs::PixelFormat::BayerGBRG},
                                                              {"BGGR", fs::PixelFormat::BayerBGGR}};
    for (const char* name : {"sin_haz", "haz_dentro"})
        for (const auto& [mosaic, format] : phases)
            for (json series : ref["series"])
            {
                if (series["nombre"] != name)
                    continue;
                series["comun"]["mosaico"] = mosaic;
                std::vector<cv::Mat> images;
                for (std::size_t i = 0; i < series["fotogramas"].size(); ++i)
                    images.push_back(satellite_test::draw_frame(series, i));
                core::SatelliteDetector detector{core::SatelliteConfig{}};
                const auto out = run(detector, frames_of(images, format));
                for (std::size_t i = 2; i < out.size(); ++i)
                {
                    const json& truth = series["fotogramas"][i]["fuentes"][0];
                    const double error = std::hypot(out[i].x_px - truth[0].get<double>(),
                                                    out[i].y_px - truth[1].get<double>());
                    if (!out[i].found || error > 1.0)
                        std::fprintf(stderr, "%s, %s, fotograma %zu: candidata %d, error %.2f px\n", name, mosaic, i,
                                     out[i].found, error);
                    CHECK(out[i].found && error <= 1.0);
                }
                if (std::string(name) == "haz_dentro")
                {
                    // Color del láser de la escena: R/G 0,25 y B/G 0,32. Con la fase mal, R y B salen cambiados.
                    CHECK(detector.diagnostics().laser_colour.has_value());
                    CHECK_NEAR(detector.diagnostics().laser_colour->first, 0.25, 0.02);
                    CHECK_NEAR(detector.diagnostics().laser_colour->second, 0.32, 0.02);
                }
            }
}

}   // namespace

int main()
{
    for (const fs::PixelFormat format : {fs::PixelFormat::Mono, fs::PixelFormat::BayerRGGB})
    {
        test_nothing_to_measure(format);
        test_reset(format);
        test_change_in_the_middle(format);
        test_new_series(format);
        test_16_bits(format);
    }
    test_bayer_phases();
    std::printf("UT_SatelliteRobust: OK\n");
    return 0;
}
