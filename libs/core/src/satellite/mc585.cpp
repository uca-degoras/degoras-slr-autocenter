/// @file mc585.cpp
/// Método de la 585MC (port de `Detector585` de `satelite_585.py`, método `colores` con el color del láser estimado y
/// el centroide «ventana» del fotograma actual).
///
/// El satélite refleja luz blanca y el láser es verde. Fuera del haz se busca en la luminancia, que tiene menos ruido;
/// dentro, en el mapa de luz blanca.

// C++ INCLUDES
#include <algorithm>    // std::max, std::min, std::any_of
#include <cmath>        // std::hypot, std::ceil, std::nearbyint
#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint8_t, std::uint16_t
#include <deque>        // std::deque
#include <limits>       // std::numeric_limits
#include <utility>      // std::move

// OPENCV INCLUDES
#include <opencv2/imgproc.hpp>  // cv::blur

// PROJECT INCLUDES
#include "satellite/image_ops.hpp"
#include "satellite/mc585.hpp"
#include "satellite/mc585_ops.hpp"

// NAMESPACES
namespace degoras::core::satellite
{

namespace
{

// Qué se considera compacto, en píxeles de trabajo.
constexpr int kBackgroundCell = 48;
constexpr int kMinArea = 8;
constexpr int kMaxArea = 1500;
constexpr int kMaxSide = 60;
constexpr double kMaxElongation = 2.5;

constexpr int kLocalMean = 41;              // media local que se quita dentro del haz
constexpr double kMinCurrentSnr = 3.0;      // por debajo, el centroide del fotograma actual es dudoso

/// Lo que se guarda de cada fotograma de la ventana.
struct Sample
{
    Rgb planes;
    SaturatedRuns saturated;
};

double distance(cv::Point2d a, cv::Point2d b) { return std::hypot(a.x - b.x, a.y - b.y); }

/// Centro de un píxel de trabajo, en píxeles del fotograma.
cv::Point2d to_frame(cv::Point2d work)
{
    constexpr double kCentre = (kWorkPixel - 1) / 2.0;
    return {work.x * kWorkPixel + kCentre, work.y * kWorkPixel + kCentre};
}

/// Mapa de detección, cada zona en unidades de su propio ruido.
cv::Mat significance(const Rgb& rgb, const cv::Mat& field, const cv::Mat& beam, const Colour& white,
                     const Colour& laser)
{
    Rgb flat;
    for (std::size_t i = 0; i < rgb.size(); ++i)
    {
        cv::Mat plane(rgb[i].size(), CV_32FC1, cv::Scalar(median(rgb[i], field)));
        rgb[i].copyTo(plane, field);
        cv::subtract(plane, background_noise(plane, kBackgroundCell).background, flat[i]);
    }
    const cv::Mat luminance = (flat[0] + flat[1] + flat[2]) / 3.0;
    const bool any_beam = !beam.empty() && cv::countNonZero(beam) > 0;
    cv::Mat quiet;      // campo fuera del haz; si el haz lo llena, todo el campo
    if (any_beam) cv::bitwise_and(field, ~beam, quiet);
    if (quiet.empty() || cv::countNonZero(quiet) == 0) quiet = field;
    cv::Mat z = cv::Mat::zeros(luminance.size(), CV_32FC1);
    cv::Mat(luminance / noise_level(luminance, quiet)).copyTo(z, field);
    if (any_beam)
    {
        // Se quita además la media local, por si el color del láser deja un resto suave.
        const cv::Mat bright = decompose(flat, white, laser).white;
        cv::Mat local;
        cv::blur(bright, local, {kLocalMean, kLocalMean}, {-1, -1}, cv::BORDER_REFLECT);
        cv::Mat high;
        cv::subtract(bright, local, high);
        cv::Mat(high / noise_level(high, beam)).copyTo(z, beam);
    }
    return z;
}

/// Máximo de 5 × 5 alrededor de `p` en el fotograma en bruto, en la escala de 16 bits de `Frame::image`.
double peak_around(const frame_source::Frame& frame, cv::Point2d p)
{
    const auto& image = frame.image;
    const int ix = static_cast<int>(std::nearbyint(p.x));
    const int iy = static_cast<int>(std::nearbyint(p.y));
    std::uint16_t top = 0;
    for (int y = std::max(0, iy - 2); y < std::min(image.height, iy + 3); ++y)
        for (int x = std::max(0, ix - 2); x < std::min(image.width, ix + 3); ++x) top = std::max(top, image.at(x, y));
    return top;
}

}   // namespace

struct Mc585Detector::Impl
{
    explicit Impl(Mc585SatelliteConfig config) : cfg(std::move(config)) {}

    /// La mancha compacta más cercana a la posición anterior, dentro de la puerta; sin ella, la más cercana al centro
    /// de búsqueda.
    std::optional<Blob> choose(const std::vector<Blob>& blobs, cv::Size size) const
    {
        cv::Point2d centre(cfg.field_cx * size.width, cfg.field_cy * size.height);
        if (cfg.search_px) centre = {cfg.search_px->first / kWorkPixel, cfg.search_px->second / kWorkPixel};
        if (position) centre = *position;
        double best = position ? cfg.gate : std::numeric_limits<double>::infinity();
        std::optional<Blob> chosen;
        for (const Blob& b : blobs)
        {
            if (b.area > kMaxArea || b.elongation > kMaxElongation || std::max(b.width, b.height) > kMaxSide) continue;
            const double d = distance({b.x, b.y}, centre);
            if (chosen ? d < best : d <= best)
            {
                best = d;
                chosen = b;
            }
        }
        return chosen;
    }

    void forget() noexcept
    {
        position.reset();
        hits = 0;
    }

    Mc585SatelliteConfig cfg;
    std::deque<Sample> window;
    cv::Mat field;                              // del tamaño de los planos de trabajo
    std::optional<cv::Point2d> position;        // última mancha elegida, en píxeles de trabajo
    int hits = 0;
};

Mc585Detector::Mc585Detector(Mc585SatelliteConfig config) : impl_(std::make_unique<Impl>(std::move(config))) {}
Mc585Detector::~Mc585Detector() = default;

DetectionOutcome Mc585Detector::detect(const frame_source::Frame& frame, SatelliteDiagnostics& diagnostics)
{
    Impl& s = *impl_;
    diagnostics = {};
    DetectionOutcome out;

    Rgb planes = bin_bayer(frame);
    if (planes[0].empty()) return out;
    const cv::Size size = planes[0].size();
    if (s.field.size() != size) s.field = field_mask(size, s.cfg);
    if (cv::countNonZero(s.field) == 0) return out;     // imagen de pocos píxeles de trabajo

    // SUPUESTO: una ventana menor que 1 es un error de configuración y se trata como 1.
    const auto frames = static_cast<std::size_t>(std::max(1, s.cfg.median_frames));
    s.window.push_back({std::move(planes), find_saturated(frame)});
    if (s.window.size() > frames) s.window.pop_front();
    if (s.window.size() < frames) return out;

    Rgb rgb;
    for (std::size_t i = 0; i < rgb.size(); ++i)
    {
        std::vector<cv::Mat> series;
        for (const Sample& sample : s.window) series.push_back(sample.planes[i]);
        rgb[i] = temporal_median(series);
    }

    cv::Mat beam = find_beam(rgb, s.field, s.cfg);
    Colour laser = s.cfg.laser_colour;
    if (!beam.empty())
    {
        if (s.cfg.estimate_laser_colour) laser = estimate_laser_colour(rgb, beam, s.field).value_or(laser);
        cv::bitwise_and(beam, s.field, beam);
    }
    diagnostics.laser_colour = laser;

    const cv::Mat z = significance(rgb, s.field, beam, s.cfg.white_colour, laser);
    const BlobParams params{kBackgroundCell, 1.0, s.cfg.k, kMinArea};
    const std::optional<Blob> blob = s.choose(detect_blobs(z, params, cv::Mat::zeros(size, CV_32FC1)), size);
    if (!blob)
    {
        s.forget();
        return out;
    }

    // La puerta sigue a la mancha aunque su centroide salga dudoso.
    s.position = cv::Point2d(blob->x, blob->y);
    ++s.hits;
    diagnostics.snr = blob->snr;
    diagnostics.hits = s.hits;
    diagnostics.gate_confirmed = s.hits >= s.cfg.gate_hits;
    diagnostics.in_beam = !beam.empty() && beam.at<std::uint8_t>(static_cast<int>(std::nearbyint(blob->y)),
                                                                 static_cast<int>(std::nearbyint(blob->x))) != 0;

    const int radius = std::max(4, static_cast<int>(std::ceil(0.6 * std::max(blob->width, blob->height))));
    const cv::Point2d cog = centroid_cog(z, *s.position, radius);
    const cv::Point2d estimated = to_frame(centroid_window(z, cog, std::max(1.0, radius / 4.0)));
    const CurrentCentroid current = centroid_current(frame, estimated, radius * kWorkPixel, diagnostics.in_beam,
                                                     s.cfg.white_colour, laser);
    const double max_jump = std::max(s.cfg.gate, static_cast<double>(radius)) * kWorkPixel;
    if (current.snr < kMinCurrentSnr || distance(current.position, estimated) > max_jump)
    {
        diagnostics.doubtful = true;
        return out;
    }

    out.found = true;
    out.x_px = current.position.x;
    out.y_px = current.position.y;
    out.peak_adu = peak_around(frame, current.position);
    out.saturated = std::any_of(s.window.begin(), s.window.end(), [&](const Sample& sample)
                                { return is_saturated(sample.saturated, current.position, radius * kWorkPixel / 2); });
    return out;
}

void Mc585Detector::reset() noexcept
{
    impl_->window.clear();
    impl_->forget();
}

}   // namespace degoras::core::satellite
