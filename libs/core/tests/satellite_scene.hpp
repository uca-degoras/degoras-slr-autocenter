/// @file satellite_scene.hpp
/// Datos de los tests del modo satélite (issue #44): lee los JSON de tests/data/satelite y reconstruye sus imágenes,
/// que son muestras PNG o escenas definidas por fórmula. Es la misma fórmula que `dibujar` en
/// `prototypes/python/prototipo_satelite/pruebas/generar_referencias_cpp.py`, que genera los JSON.

#pragma once

// C++ INCLUDES
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// THIRD PARTY INCLUDES
#include <nlohmann/json.hpp>
#include <opencv2/core.hpp>

// PROJECT INCLUDES
#include "frame_source/frame_source.hpp"
#include "io/png_io.h"      // dpot::io::loadFrame

namespace satellite_test
{

using json = nlohmann::json;

/// Lee un JSON. Si falta o no es válido, el test falla: los datos van en el repositorio.
inline json load_json(const std::string& path)
{
    std::ifstream in(path);
    json j = json::parse(in, nullptr, false);
    if (j.is_discarded())
    {
        std::fprintf(stderr, "no se puede leer %s\n", path.c_str());
        std::exit(1);
    }
    return j;
}

/// PNG de 8 bits como CV_32FC1 en la escala de 0 a 255.
inline cv::Mat load_png(const std::string& path)
{
    dpot::common::Frame f;
    std::string error;
    if (!dpot::io::loadFrame(path, f, &error) || f.bitDepth != 8)
    {
        std::fprintf(stderr, "no se puede leer %s: %s\n", path.c_str(), error.c_str());
        std::exit(1);
    }
    cv::Mat img(f.height, f.width, CV_32FC1);
    for (int y = 0; y < f.height; ++y)
        for (int x = 0; x < f.width; ++x)
            img.at<float>(y, x) = static_cast<float>(f.raw(x, y));
    return img;
}

/// Ruido casi gaussiano de sigma 1, función de (x, y, semilla).
inline double scene_noise(int x, int y, std::uint32_t seed)
{
    std::uint32_t h = static_cast<std::uint32_t>(x) * 73856093u ^ static_cast<std::uint32_t>(y) * 19349663u ^
                      seed * 83492791u;
    for (int i = 0; i < 2; ++i)
        h = (h ^ (h >> 16)) * 0x45D9F3Bu;
    h ^= h >> 16;
    const std::uint32_t sum = (h & 255u) + ((h >> 8) & 255u) + ((h >> 16) & 255u) + ((h >> 24) & 255u);
    return (static_cast<double>(sum) - 510.0) / 147.8;
}

/// Suma una gaussiana evaluada en el centro de cada píxel, en una caja de ±5 sigma. `img` es CV_64FC1.
inline void add_gaussian(cv::Mat& img, double x, double y, double amplitude, double sx, double sy)
{
    const int r = static_cast<int>(std::ceil(5.0 * std::max(sx, sy)));
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    for (int v = std::max(0, iy - r); v < std::min(img.rows, iy + r + 1); ++v)
        for (int u = std::max(0, ix - r); u < std::min(img.cols, ix + r + 1); ++u)
            img.at<double>(v, u) +=
                amplitude * std::exp(-((u - x) * (u - x) / (2 * sx * sx) + (v - y) * (v - y) / (2 * sy * sy)));
}

/// Imagen CV_32FC1 de una escena. Las claves que faltan valen cero.
inline cv::Mat draw_scene(const json& s)
{
    if (s.contains("png"))
        return load_png(s["png"].get<std::string>());

    const int w = s["ancho"].get<int>(), h = s["alto"].get<int>();
    cv::Mat objects = cv::Mat::zeros(h, w, CV_64FC1);
    for (const json& f : s.value("fuentes", json::array()))
        add_gaussian(objects, f[0], f[1], f[2], f[3], f[4]);
    if (s.contains("estrellas"))
    {
        const json& t = s["trazo"];
        const std::vector<double> field = s.value("campo", std::vector<double>{0.0, 0.0});
        const int n = t["n"].get<int>();
        const double dx = t["dx"], dy = t["dy"], sigma = t["sigma"];
        for (const json& e : s["estrellas"])
            for (int i = 0; i < n; ++i)
                add_gaussian(objects, e[0].get<double>() + field[0] + dx * i / n,
                             e[1].get<double>() + field[1] + dy * i / n, e[2].get<double>() / n, sigma, sigma);
    }

    // Factor de color de cada píxel según la fase del mosaico; 1 sin mosaico.
    const std::string mosaic = s.value("mosaico", std::string());
    const std::vector<double> one{1.0, 1.0, 1.0};
    const std::vector<double> sky = s.value("color_base", one), white = s.value("color_fuentes", one),
                              laser = s.value("color_haz", one);
    const auto channel = [&mosaic](int x, int y) -> std::size_t
    {
        const char c = mosaic.empty() ? 'R' : mosaic[static_cast<std::size_t>(2 * (y % 2) + x % 2)];
        return c == 'R' ? 0 : c == 'G' ? 1 : 2;
    };

    const double base = s["base"].get<double>(), noise = s.value("ruido", 0.0);
    const std::vector<double> slope = s.value("gradiente", std::vector<double>{0.0, 0.0});
    const std::uint32_t seed = s.value("semilla", 1u);
    const json beam = s.value("haz", json());
    const double bx = beam.is_null() ? 0.0 : beam["x"].get<double>();
    const double by = beam.is_null() ? 0.0 : beam["y"].get<double>();
    const double ba = beam.is_null() ? 0.0 : beam["amplitud"].get<double>();
    const double bs = beam.is_null() ? 1.0 : beam["sigma"].get<double>();
    const double spread = beam.is_null() ? 0.0 : beam["apertura"].get<double>();

    cv::Mat img(h, w, CV_64FC1);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const std::size_t c = channel(x, y);
            double v = (base + slope[0] * x + slope[1] * y) * sky[c] + objects.at<double>(y, x) * white[c];
            if (ba > 0.0 && y >= by)
            {
                const double sigma = bs + spread * (y - by);
                v += ba * std::exp(-((x - bx) * (x - bx)) / (2 * sigma * sigma)) * laser[c];
            }
            if (noise > 0.0)
                v += noise * scene_noise(x, y, seed);
            img.at<double>(y, x) = v;
        }
    for (const json& p : s.value("pixeles", json::array()))
        img.at<double>(p[1].get<int>(), p[0].get<int>()) = p[2].get<double>();

    cv::Mat out(h, w, CV_32FC1);
    const bool round = s.value("redondear", true);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const double v = img.at<double>(y, x);
            out.at<float>(y, x) = static_cast<float>(round ? std::clamp(std::nearbyint(v), 0.0, 255.0) : v);
        }
    return out;
}

/// Fotograma `i` de una serie de detector_*.json: lo común de la serie más lo propio del fotograma.
inline cv::Mat draw_frame(const json& series, std::size_t i)
{
    const json& frame = series["fotogramas"][i];
    if (series.contains("png"))
        return load_png(series["png"].get<std::string>() + "/" + frame["png"].get<std::string>());
    json scene = series["comun"];
    for (const auto& [key, value] : frame.items())
        scene[key] = value;
    return draw_scene(scene);
}

/// Suma de los píxeles de una imagen de 8 bits, para compararla con la del JSON.
inline std::int64_t pixel_sum(const cv::Mat& img)
{
    return static_cast<std::int64_t>(std::llround(cv::sum(img)[0]));
}

/// Serie de la cámara `camera_id` con imágenes de este tamaño. El volteo es el que espera config/calibration.json.
inline std::shared_ptr<frame_source::SeriesInfo> image_series(const std::string& camera_id, cv::Size size,
                                                              frame_source::PixelFormat format)
{
    auto s = std::make_shared<frame_source::SeriesInfo>();
    s->source_name = "memoria";
    s->camera_id = camera_id;
    s->width = size.width;
    s->height = size.height;
    s->sensor_pattern = format;
    if (camera_id == "ASI2600MM")
        s->acquisition_flip = frame_source::FlipMode::Horizontal;
    s->colour_format = "RAW8";
    return s;
}

/// Fotograma de 8 bits con los píxeles de `img` (0 a 255), en la escala de 16 bits que usan las fuentes.
inline std::shared_ptr<frame_source::Frame> image_frame(const cv::Mat& img, std::uint64_t index,
                                                        std::shared_ptr<const frame_source::SeriesInfo> series)
{
    auto f = std::make_shared<frame_source::Frame>();
    f->index = index;
    f->pixel_format = series->sensor_pattern;
    f->series = std::move(series);
    f->image.width = img.cols;
    f->image.height = img.rows;
    f->image.bitDepth = 8;
    f->image.px.reserve(img.total());
    for (int y = 0; y < img.rows; ++y)
        for (int x = 0; x < img.cols; ++x)
            f->image.px.push_back(static_cast<std::uint16_t>(img.at<float>(y, x) * 257.0F));
    return f;
}

}   // namespace satellite_test
