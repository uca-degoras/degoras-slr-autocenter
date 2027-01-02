/// @file rasa_field.cpp
/// Movimiento del campo de estrellas en la RASA.

// C++ INCLUDES
#include <algorithm>    // std::max, std::min, std::clamp, std::fill, std::partial_sort
#include <cmath>        // std::floor
#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint8_t, std::uint16_t
#include <numeric>      // std::iota

// OPENCV INCLUDES
#include <opencv2/imgproc.hpp>  // cv::dilate

// PROJECT INCLUDES
#include "satellite/image_ops.hpp"
#include "satellite/rasa_beam.hpp"
#include "satellite/rasa_field.hpp"
#include "satellite/rasa_regions.hpp"

// NAMESPACES
namespace degoras::core::satellite
{

namespace
{

constexpr double kFullScale = 257.0;        // de la escala de 16 bits a la de 0 a 255
constexpr std::size_t kMaxStars = 120;
constexpr int kMinStarArea = 3;             // a media resolución
constexpr double kStarSigmas = 5.0;
constexpr int kBeamMargin = 15;             // MARGEN_HAZ: dilatación del haz, en bloques de 8 píxeles del fotograma
constexpr int kMaxShift = 400;              // desplazamiento máximo entre fotogramas, en píxeles
constexpr int kVoteRadius = 4;              // dos votos coinciden si distan menos
constexpr int kMinVotes = 3;

/// Uno de cada `step` píxeles del fotograma, en la escala de 0 a 255.
cv::Mat sample(const cv::Mat& frame, int step)
{
    cv::Mat out((frame.rows + step - 1) / step, (frame.cols + step - 1) / step, CV_32FC1);
    for (int y = 0; y < out.rows; ++y)
    {
        const std::uint16_t* src = frame.ptr<std::uint16_t>(y * step);
        float* dst = out.ptr<float>(y);
        for (int x = 0; x < out.cols; ++x) dst[x] = static_cast<float>(src[x * step]) / static_cast<float>(kFullScale);
    }
    return out;
}

/// int(v) de Python, limitado a [0, size].
int edge(double v, int size) { return static_cast<int>(std::clamp(v, 0.0, static_cast<double>(size))); }

}   // namespace

std::vector<cv::Point> star_positions(const cv::Mat& frame, cv::Point2d centre, double half_side)
{
    if (frame.empty()) return {};
    CV_Assert(frame.type() == CV_16UC1);

    const cv::Mat coarse = sample(frame, 8);
    const double sky = median(coarse);
    const double limit = (sky + kStarSigmas * std::max(robust_sigma(coarse), 1.0)) * kFullScale;
    // Con enteros, «> límite» equivale a «> parte entera del límite».
    const auto threshold = static_cast<std::uint16_t>(std::min(std::floor(limit), 65535.0));

    // La región del haz: todo lo que brilla por encima del cielo en una versión muy suavizada, no solo las manchas
    // grandes (sus bordes se rompen en miles de motas).
    cv::Mat beam = beam_mask_half(sample(frame, 4));
    if (!beam.empty())
    {
        cv::Mat blocks((beam.rows + 1) / 2, (beam.cols + 1) / 2, CV_8UC1);
        for (int y = 0; y < blocks.rows; ++y)
            for (int x = 0; x < blocks.cols; ++x) blocks.at<std::uint8_t>(y, x) = beam.at<std::uint8_t>(2 * y, 2 * x);
        cv::dilate(blocks, beam, cv::getStructuringElement(cv::MORPH_CROSS, {3, 3}), {-1, -1}, kBeamMargin);
    }

    cv::Mat bright((frame.rows + 1) / 2, (frame.cols + 1) / 2, CV_8UC1);
    const double side = half_side / 2.0;
    const int hide_y = edge(centre.y / 2.0 - side, bright.rows);
    const int hide_x0 = edge(centre.x / 2.0 - side, bright.cols);
    const int hide_x1 = std::max(hide_x0, edge(centre.x / 2.0 + side, bright.cols));
    for (int y = 0; y < bright.rows; ++y)
    {
        const std::uint16_t* src = frame.ptr<std::uint16_t>(2 * y);
        std::uint8_t* dst = bright.ptr<std::uint8_t>(y);
        for (int x = 0; x < bright.cols; ++x) dst[x] = src[2 * x] > threshold ? 255 : 0;
        if (y >= hide_y) std::fill(dst + hide_x0, dst + hide_x1, std::uint8_t{0});
        if (beam.empty()) continue;
        const std::uint8_t* hide = beam.ptr<std::uint8_t>(y / 4);
        for (int x = 0; x < bright.cols; ++x) dst[x] = hide[x / 4] != 0 ? 0 : dst[x];
    }

    const std::vector<Region> regions = find_regions(bright, Connectivity::Eight).regions;
    std::vector<std::size_t> order(regions.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    const std::size_t n = std::min(kMaxStars, order.size());
    std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(n), order.end(),
                      [&regions](std::size_t a, std::size_t b)
                      { return regions[a].area != regions[b].area ? regions[a].area > regions[b].area : a > b; });
    std::vector<cv::Point> out;
    for (std::size_t i = 0; i < n && regions[order[i]].area >= kMinStarArea; ++i)
    {
        const Region& r = regions[order[i]];
        out.emplace_back(r.x0 + r.x1 - 1, r.y0 + r.y1 - 1);     // (inicio + fin - 1) / 2, por 2 de la media resolución
    }
    return out;
}

std::optional<cv::Point2d> field_shift(const std::vector<cv::Point>& before, const std::vector<cv::Point>& after)
{
    if (before.size() < 3 || after.size() < 3) return std::nullopt;

    // Los desplazamientos son enteros: un histograma en dos dimensiones da los mismos votos que comparar cada pareja
    // con todas las demás. El margen evita comprobar los bordes al sumar los vecinos.
    constexpr int kOrigin = kMaxShift + kVoteRadius;
    constexpr int kSide = 2 * kOrigin + 1;
    cv::Mat votes = cv::Mat::zeros(kSide, kSide, CV_32SC1);
    std::vector<cv::Point> shifts;
    for (const cv::Point& a : before)
    {
        for (const cv::Point& b : after)
        {
            const cv::Point d = b - a;
            if (std::abs(d.x) > kMaxShift || std::abs(d.y) > kMaxShift || d.dot(d) > kMaxShift * kMaxShift) continue;
            shifts.push_back(d);
            ++votes.at<int>(d.y + kOrigin, d.x + kOrigin);
        }
    }

    // Votos a menos de kVoteRadius de `d` y su suma.
    const auto around = [&votes](cv::Point d, cv::Point2d* sum)
    {
        int n = 0;
        for (int dy = 1 - kVoteRadius; dy < kVoteRadius; ++dy)
        {
            const int* row = votes.ptr<int>(d.y + dy + kOrigin);
            for (int dx = 1 - kVoteRadius; dx < kVoteRadius; ++dx)
            {
                if (dx * dx + dy * dy >= kVoteRadius * kVoteRadius) continue;
                const int here = row[d.x + dx + kOrigin];
                n += here;
                if (sum != nullptr) *sum += cv::Point2d(here * (d.x + dx), here * (d.y + dy));
            }
        }
        return n;
    };

    int best = 0;
    cv::Point winner;
    for (const cv::Point& d : shifts)
    {
        const int n = around(d, nullptr);
        if (n > best)   // con empate, la primera pareja
        {
            best = n;
            winner = d;
        }
    }
    if (best < kMinVotes) return std::nullopt;
    cv::Point2d sum;
    around(winner, &sum);
    return sum / static_cast<double>(best);
}

}   // namespace degoras::core::satellite
