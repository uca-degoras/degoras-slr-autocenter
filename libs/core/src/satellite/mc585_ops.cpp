/// @file mc585_ops.cpp
/// Etapas del método de la 585MC (port de `satelite_585.py`); el contrato está en la cabecera.
///
/// SUPUESTO: con un ancho o un alto impar se ignora la última columna o fila. El prototipo falla en ese caso, porque
/// los dos planos verdes salen de distinto tamaño.

// C++ INCLUDES
#include <algorithm>    // std::max, std::min, std::fill
#include <cmath>        // std::nearbyint, std::hypot, std::sqrt, std::abs
#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint16_t, std::uint32_t
#include <initializer_list> // std::initializer_list
#include <limits>       // std::numeric_limits

// OPENCV INCLUDES
#include <opencv2/core/utility.hpp>     // cv::parallel_for_
#include <opencv2/imgproc.hpp>          // cv::medianBlur, cv::dilate, cv::connectedComponentsWithStats

// PROJECT INCLUDES
#include "satellite/image_ops.hpp"
#include "satellite/mc585_ops.hpp"

// NAMESPACES
namespace degoras::core::satellite
{

namespace
{

constexpr int kBin = kWorkPixel / 2;            // agrupación sobre los planos de color (`BIN`)
constexpr float kScale = 257.0F;                // de la escala de 16 bits de `Frame::image` a la del prototipo
constexpr double kMinNoise = 0.15;
constexpr double kMinBeamSignal = 3.0;
constexpr int kMinBeamArea = 600;               // un haz es mucho mayor que un satélite (`min_area_haz`)
constexpr double kMinLaserColour = -0.02;       // estimación admisible (`rango_color_laser`)
constexpr double kMaxLaserColour = 0.45;
constexpr int kMinSaturated = 4;                // varios píxeles, para no contar uno caliente suelto

/// Posición de cada color en el bloque de 2 × 2: 0 y 1 en la primera fila, 2 y 3 en la segunda.
struct MosaicPhase
{
    int r;
    int g1;
    int g2;
    int b;
};

MosaicPhase phase_of(frame_source::PixelFormat format) noexcept
{
    using frame_source::PixelFormat;
    switch (format)
    {
        case PixelFormat::BayerGRBG: return {1, 0, 3, 2};
        case PixelFormat::BayerGBRG: return {2, 0, 3, 1};
        case PixelFormat::BayerBGGR: return {3, 1, 2, 0};
        default:                     return {0, 1, 2, 3};
    }
}

cv::Mat median3(const cv::Mat& plane)
{
    // medianBlur repite el borde y SciPy lo refleja: con radio 1 es lo mismo.
    cv::Mat out;
    cv::medianBlur(plane, out, 3);
    return out;
}

int round_even(double v) { return static_cast<int>(std::nearbyint(v)); }

cv::Mat dilated(const cv::Mat& mask, int iterations)
{
    cv::Mat out;
    cv::dilate(mask, out, cv::getStructuringElement(cv::MORPH_CROSS, {3, 3}), {-1, -1}, iterations);
    return out;
}

/// Vista de un vector como imagen de una fila.
cv::Mat as_row(std::vector<float>& v) { return {1, static_cast<int>(v.size()), CV_32FC1, v.data()}; }

std::vector<float> values_in(const cv::Mat& img, const cv::Mat& mask)
{
    std::vector<float> out;
    for (int y = 0; y < img.rows; ++y)
    {
        const float* row = img.ptr<float>(y);
        const auto* use = mask.ptr<std::uint8_t>(y);
        for (int x = 0; x < img.cols; ++x)
            if (use[x] != 0) out.push_back(row[x]);
    }
    return out;
}

/// Recta v = a·g + b de los elementos con `use`, con el mismo criterio que `numpy.polyfit` de grado 1 en float32:
/// columnas normalizadas y mínimos cuadrados por valores singulares, sin los menores de n·eps veces el mayor.
std::pair<float, float> fit_line(const std::vector<float>& g, const std::vector<float>& v,
                                 const std::vector<std::uint8_t>& use)
{
    double n = 0.0;
    double sg = 0.0;
    double sgg = 0.0;
    double sv = 0.0;
    double sgv = 0.0;
    for (std::size_t i = 0; i < g.size(); ++i)
    {
        if (use[i] == 0) continue;
        const double x = g[i];
        const double y = v[i];
        n += 1.0;
        sg += x;
        sgg += x * x;
        sv += y;
        sgv += x * y;
    }
    // Sin píxeles con los que ajustar, pendiente 0. Aquí el prototipo da un error.
    if (!(sgg > 0.0)) return {0.0F, n > 0.0 ? static_cast<float>(sv / n) : 0.0F};
    // Con las dos columnas de norma 1, AᵀA = [1 c; c 1]: valores propios 1 ± c y vectores propios (1, ±1)/√2.
    const double norm_g = std::sqrt(sgg);
    const double norm_1 = std::sqrt(n);
    const double c = std::min(sg / (norm_g * norm_1), 1.0);
    const double pg = sgv / norm_g;
    const double p1 = sv / norm_1;
    const double plus = (pg + p1) / 2.0 / (1.0 + c);
    const double rcond = n * static_cast<double>(std::numeric_limits<float>::epsilon());
    const double minus = std::sqrt((1.0 - c) / (1.0 + c)) > rcond ? (pg - p1) / 2.0 / (1.0 - c) : 0.0;
    return {static_cast<float>((plus + minus) / norm_g), static_cast<float>((plus - minus) / norm_1)};
}

/// Pendiente de `v` frente a `g`. En cada vuelta se descartan los píxeles con luz que no es del láser.
double laser_slope(const std::vector<float>& g, const std::vector<float>& v)
{
    std::vector<std::uint8_t> use(g.size(), 1);
    std::vector<float> rest(g.size());
    float a = 0.0F;
    for (int lap = 0; lap < 4; ++lap)
    {
        const auto line = fit_line(g, v, use);
        a = line.first;
        for (std::size_t i = 0; i < g.size(); ++i) rest[i] = v[i] - (a * g[i] + line.second);
        const float s = static_cast<float>(robust_sigma(as_row(rest)) + 1e-3);
        for (std::size_t i = 0; i < g.size(); ++i)
            use[i] = rest[i] < 2.5F * s && rest[i] > -4.0F * s ? 1 : 0;
    }
    return a;
}

}   // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Mosaico

Rgb bin_bayer(const frame_source::Frame& frame)
{
    const auto& image = frame.image;
    const cv::Size plane(image.width / 2, image.height / 2);
    const cv::Size work(plane.width / kBin, plane.height / kBin);
    if (work.empty()) return {};

    Rgb out;
    for (cv::Mat& m : out) m.create(work, CV_32FC1);
    const MosaicPhase phase = phase_of(frame.pixel_format);

    // Por franjas independientes: los datos de cada una caben en la caché y las franjas se reparten entre hilos. La
    // mediana de 3 × 3 necesita una fila más por cada lado.
    constexpr int kBandRows = 8;
    const int bands = (work.height + kBandRows - 1) / kBandRows;
    const auto process = [&](const cv::Range& range)
    {
        std::array<cv::Mat, 4> split;
        std::array<cv::Mat, 4> clean;
        std::vector<std::uint32_t> columns(static_cast<std::size_t>(work.width) * kBin);
        for (int band = range.start; band < range.end; ++band)
        {
            const int w0 = band * kBandRows;
            const int w1 = std::min(work.height, w0 + kBandRows);
            const int p0 = std::max(0, w0 * kBin - 1);
            const int p1 = std::min(plane.height, w1 * kBin + 1);
            // Cada fila del fotograma alterna dos colores: es una imagen de dos canales. cv::split los separa.
            const std::size_t step = 2 * static_cast<std::size_t>(image.width) * sizeof(std::uint16_t);
            for (int half = 0; half < 2; ++half)
            {
                auto* first = const_cast<std::uint16_t*>(image.row(2 * p0 + half));     // cv::Mat no admite const
                const cv::Mat pairs(p1 - p0, plane.width, CV_16UC2, first, step);
                cv::split(pairs, split.data() + 2 * half);
            }
            for (std::size_t i = 0; i < split.size(); ++i) cv::medianBlur(split[i], clean[i], 3);

            for (int w = w0; w < w1; ++w)
            {
                // Suma de kBin × kBin muestras de uno o dos planos; en enteros es exacta.
                const auto bin = [&](cv::Mat& dst, std::initializer_list<int> planes)
                {
                    std::fill(columns.begin(), columns.end(), 0U);
                    for (const int i : planes)
                        for (int k = 0; k < kBin; ++k)
                        {
                            const auto* row = clean[static_cast<std::size_t>(i)].ptr<std::uint16_t>(w * kBin - p0 + k);
                            for (std::size_t x = 0; x < columns.size(); ++x) columns[x] += row[x];
                        }
                    float* d = dst.ptr<float>(w);
                    const double scale = 1.0 / (static_cast<double>(planes.size()) * kBin * kBin);
                    for (int x = 0; x < work.width; ++x)
                    {
                        std::uint32_t sum = 0;
                        for (int k = 0; k < kBin; ++k) sum += columns[static_cast<std::size_t>(x * kBin + k)];
                        // Dividir primero entre 257 deja exactos los datos de 8 bits.
                        d[x] = static_cast<float>(sum / double{kScale} * scale);
                    }
                };
                bin(out[0], {phase.r});
                bin(out[1], {phase.g1, phase.g2});
                bin(out[2], {phase.b});
            }
        }
    };
    cv::parallel_for_(cv::Range(0, bands), process);
    return out;
}

// ---------------------------------------------------------------------------------------------------------------------
// Campo, color y haz

cv::Mat field_mask(cv::Size size, const Mc585SatelliteConfig& config)
{
    cv::Mat out(size, CV_8UC1);
    for (int y = 0; y < size.height; ++y)
    {
        auto* row = out.ptr<std::uint8_t>(y);
        const double dy = y - config.field_cy * size.height;
        for (int x = 0; x < size.width; ++x)
            row[x] = std::hypot(x - config.field_cx * size.width, dy) <= config.field_radius * size.width ? 255 : 0;
    }
    return out;
}

LightMaps decompose(const Rgb& rgb, const Colour& white, const Colour& laser)
{
    // R = rw·blanco + rl·láser; G = blanco + láser; B = bw·blanco + bl·láser.
    const cv::Matx32d mix(white.first, laser.first, 1.0, 1.0, white.second, laser.second);
    cv::Mat inverse;
    cv::invert(mix, inverse, cv::DECOMP_SVD);   // pseudoinversa, como numpy.linalg.pinv
    const auto* iw = inverse.ptr<double>(0);
    const auto* il = inverse.ptr<double>(1);

    LightMaps out{cv::Mat(rgb[0].size(), CV_32FC1), cv::Mat(rgb[0].size(), CV_32FC1)};
    for (int y = 0; y < rgb[0].rows; ++y)
    {
        const float* r = rgb[0].ptr<float>(y);
        const float* g = rgb[1].ptr<float>(y);
        const float* b = rgb[2].ptr<float>(y);
        float* w = out.white.ptr<float>(y);
        float* l = out.laser.ptr<float>(y);
        for (int x = 0; x < rgb[0].cols; ++x)
        {
            w[x] = static_cast<float>(iw[0] * r[x] + iw[1] * g[x] + iw[2] * b[x]);
            l[x] = static_cast<float>(il[0] * r[x] + il[1] * g[x] + il[2] * b[x]);
        }
    }
    return out;
}

double noise_level(const cv::Mat& map, const cv::Mat& mask) { return std::max(robust_sigma(map, mask), kMinNoise); }

cv::Mat find_beam(const Rgb& rgb, const cv::Mat& field, const Mc585SatelliteConfig& config)
{
    // El fondo es un solo valor por color, para no comerse el haz.
    Rgb flat;
    for (std::size_t i = 0; i < rgb.size(); ++i) cv::subtract(rgb[i], cv::Scalar(median(rgb[i], field)), flat[i]);
    const cv::Mat smooth = gaussian(decompose(flat, config.white_colour, config.laser_colour).laser, 2.0);
    const double threshold = std::max(config.k_beam_region * noise_level(smooth, field), kMinBeamSignal);
    cv::Mat above = smooth > static_cast<double>(static_cast<float>(threshold));
    cv::bitwise_and(above, field, above);

    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centres;
    const int n = cv::connectedComponentsWithStats(above, labels, stats, centres, 4, CV_32S);
    std::vector<std::uint8_t> big(static_cast<std::size_t>(n), 0);
    bool any = false;
    for (int i = 1; i < n; ++i)
    {
        if (stats.at<int>(i, cv::CC_STAT_AREA) < kMinBeamArea) continue;
        big[static_cast<std::size_t>(i)] = 255;
        any = true;
    }
    if (!any) return {};
    for (int y = 0; y < above.rows; ++y)
    {
        const int* label = labels.ptr<int>(y);
        auto* row = above.ptr<std::uint8_t>(y);
        for (int x = 0; x < above.cols; ++x) row[x] = big[static_cast<std::size_t>(label[x])];
    }
    return dilated(above, 4);
}

std::optional<Colour> estimate_laser_colour(const Rgb& rgb, const cv::Mat& beam, const cv::Mat& field)
{
    cv::Mat zone = dilated(beam, 8);
    cv::bitwise_and(zone, field, zone);
    if (cv::countNonZero(zone) < kMinBeamArea) return std::nullopt;
    const std::vector<float> g = values_in(gaussian(rgb[1], 1.0), zone);
    const auto admissible = [](double a) { return kMinLaserColour <= a && a <= kMaxLaserColour; };
    const double red = laser_slope(g, values_in(gaussian(rgb[0], 1.0), zone));
    const double blue = laser_slope(g, values_in(gaussian(rgb[2], 1.0), zone));
    if (!admissible(red) || !admissible(blue)) return std::nullopt;
    return Colour{std::max(red, 0.0), std::max(blue, 0.0)};
}

// ---------------------------------------------------------------------------------------------------------------------
// Medida en el fotograma actual

CurrentCentroid centroid_current(const frame_source::Frame& frame, cv::Point2d seed, int radius, bool in_beam,
                                 const Colour& white, const Colour& laser)
{
    const auto& image = frame.image;
    const int side = std::max(2 * radius, 64) / 2 * 2;
    const int xa = std::max(0, round_even(seed.x) - side) / 2 * 2;
    const int ya = std::max(0, round_even(seed.y) - side) / 2 * 2;
    const cv::Size size((std::min(image.width, xa + 2 * side) - xa) / 2,
                        (std::min(image.height, ya + 2 * side) - ya) / 2);
    if (size.width <= 0 || size.height <= 0) return {seed, 0.0};

    const MosaicPhase phase = phase_of(frame.pixel_format);
    Rgb rgb;
    for (cv::Mat& m : rgb) m.create(size, CV_32FC1);
    for (int y = 0; y < size.height; ++y)
    {
        const std::uint16_t* rows[2] = {image.row(ya + 2 * y) + xa, image.row(ya + 2 * y + 1) + xa};
        float* r = rgb[0].ptr<float>(y);
        float* g = rgb[1].ptr<float>(y);
        float* b = rgb[2].ptr<float>(y);
        const auto value = [&rows](int position, int x) { return rows[position / 2][2 * x + position % 2] / kScale; };
        for (int x = 0; x < size.width; ++x)
        {
            r[x] = value(phase.r, x);
            g[x] = (value(phase.g1, x) + value(phase.g2, x)) / 2.0F;
            b[x] = value(phase.b, x);
        }
    }

    // Fondo: mediana de lo que queda lejos del centro (un valor por color); si no hay nada, de toda la ventana.
    const cv::Point2d centre((seed.x - xa) / 2.0 - 0.25, (seed.y - ya) / 2.0 - 0.25);
    cv::Mat outside(size, CV_8UC1);
    for (int y = 0; y < size.height; ++y)
        for (int x = 0; x < size.width; ++x)
            outside.at<std::uint8_t>(y, x) = std::hypot(x - centre.x, y - centre.y) > 0.75 * side ? 255 : 0;
    if (cv::countNonZero(outside) == 0) outside.release();
    for (cv::Mat& m : rgb)
    {
        m = median3(m);
        cv::subtract(m, cv::Scalar(median(m, outside)), m);
    }

    cv::Mat map;
    if (in_beam)
    {
        map = decompose(rgb, white, laser).white;
        cv::subtract(map, cv::Scalar(median(map, outside)), map);
    }
    else
    {
        map = (rgb[0] + rgb[1] + rgb[2]) / 3.0;
    }
    map = gaussian(map, 1.0);

    const int r = std::max(4, radius / 2);
    const cv::Point2d cog = centroid_cog(map, centre, r);
    const cv::Point2d p = centroid_window(map, cog, std::max(2.0, r / 2.0));
    const cv::Rect top = cv::Rect(round_even(cog.x) - 2, round_even(cog.y) - 2, 5, 5) & cv::Rect({0, 0}, size);
    double peak = 0.0;
    if (!top.empty()) cv::minMaxLoc(map(top), nullptr, &peak);
    // El centro de cada bloque de 2 × 2 está a medio píxel del primero, sea cual sea la fase del mosaico.
    return {{xa + 2.0 * p.x + 0.5, ya + 2.0 * p.y + 0.5}, top.empty() ? 0.0 : peak / noise_level(map, outside)};
}

// ---------------------------------------------------------------------------------------------------------------------
// Saturación

SaturatedRuns find_saturated(const frame_source::Frame& frame)
{
    const auto& image = frame.image;
    const std::uint32_t level = frame_source::to_scaled(frame, frame.white_level);
    SaturatedRuns out(static_cast<std::size_t>(image.height));
    if (level > std::numeric_limits<std::uint16_t>::max()) return out;
    const auto limit = static_cast<std::uint16_t>(level);
    const auto process = [&](const cv::Range& range)
    {
        for (int y = range.start; y < range.end; ++y)
        {
            const std::uint16_t* row = image.row(y);
            std::uint16_t top = 0;
            for (int x = 0; x < image.width; ++x) top = std::max(top, row[x]);
            if (top < limit) continue;      // casi todas las filas
            for (int x = 0; x < image.width; ++x)
            {
                if (row[x] < limit) continue;
                const int x0 = x;
                while (x < image.width && row[x] >= limit) ++x;
                out[static_cast<std::size_t>(y)].emplace_back(x0, x);
            }
        }
    };
    cv::parallel_for_(cv::Range(0, image.height), process);
    return out;
}

bool is_saturated(const SaturatedRuns& runs, cv::Point2d p, int radius)
{
    const int ix = round_even(p.x);
    const int iy = round_even(p.y);
    const int y1 = std::min(static_cast<int>(runs.size()), iy + radius + 1);
    int count = 0;
    for (int y = std::max(0, iy - radius); y < y1; ++y)
        for (const auto& [x0, x1] : runs[static_cast<std::size_t>(y)])
            count += std::max(0, std::min(x1, ix + radius + 1) - std::max(x0, ix - radius));
    return count >= kMinSaturated;
}

}   // namespace degoras::core::satellite
