/// @file rasa_beam.cpp
/// Tratamiento del haz láser en la RASA (port de `satelite_orientado.py`).

// C++ INCLUDES
#include <algorithm>    // std::max, std::min, std::any_of, std::max_element
#include <array>        // std::array
#include <cmath>        // std::sqrt, std::hypot, std::atan2, std::cos, std::sin, std::nearbyint
#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint8_t
#include <limits>       // std::numeric_limits
#include <vector>       // std::vector

// OPENCV INCLUDES
#include <opencv2/imgproc.hpp>  // cv::dilate, cv::morphologyEx, cv::line

// PROJECT INCLUDES
#include "satellite/image_ops.hpp"
#include "satellite/rasa_beam.hpp"
#include "satellite/rasa_regions.hpp"

// NAMESPACES
namespace degoras::core::satellite
{

namespace
{

constexpr int kBeamArea = 3000;             // AREA_HAZ: píxeles a partir de los que una región brillante puede ser haz
constexpr double kBeamElongation = 1.4;     // ALARGAMIENTO_HAZ: razón de ejes mínima
constexpr double kBeamSmooth = 4.0;         // suavizado a media resolución
constexpr float kBeamOverSky = 3.0F;        // brillo mínimo sobre el cielo, ya suavizado
constexpr int kBeamDilation = 5;            // dilatación de la zona, a media resolución
constexpr int kSegmentHalf = 4;             // LARGO_SEGMENTO // 2
constexpr std::array<double, 5> kFan{-0.24, -0.12, 0.0, 0.12, 0.24};    // ABANICO, en radianes
constexpr float kReadVariance = 6.25F;      // varianza de lectura del modelo de ruido
constexpr int kTipMinArea = 200;            // píxeles mínimos del núcleo brillante
constexpr double kTipLength = 6.0;          // tramo final que se promedia, en píxeles

/// Momentos de segundo orden de un conjunto de píxeles, con peso.
class Moments
{
public:
    void add(double x, double y, double w = 1.0)
    {
        // El origen se pone en el primer píxel para no perder precisión al restar cuadrados grandes.
        if (sum_ == 0.0)
        {
            x0_ = x;
            y0_ = y;
        }
        x -= x0_;
        y -= y0_;
        sum_ += w;
        sum2_ += w * w;
        sx_ += w * x;
        sy_ += w * y;
        sxx_ += w * x * x;
        syy_ += w * y * y;
        sxy_ += w * x * y;
    }

    /// Razón de ejes, con la normalización de numpy.cov (solo cuenta para el mínimo de 1e-6).
    double elongation() const
    {
        const double norm = sum_ - sum2_ / sum_;
        const double xx = cxx() / norm;
        const double yy = cyy() / norm;
        const double mean = (xx + yy) / 2.0;
        const double half = std::hypot((xx - yy) / 2.0, cxy() / norm);
        return std::sqrt((mean + half) / std::max(mean - half, 1e-6));
    }

    /// Dirección del eje mayor, en radianes (`eje_de`). El sentido es arbitrario y nadie depende de él.
    double angle() const { return 0.5 * std::atan2(2.0 * cxy(), cxx() - cyy()); }

private:
    double cxx() const { return sxx_ - sx_ * sx_ / sum_; }
    double cyy() const { return syy_ - sy_ * sy_ / sum_; }
    double cxy() const { return sxy_ - sx_ * sy_ / sum_; }

    double x0_ = 0.0;
    double y0_ = 0.0;
    double sum_ = 0.0;
    double sum2_ = 0.0;
    double sx_ = 0.0;
    double sy_ = 0.0;
    double sxx_ = 0.0;
    double syy_ = 0.0;
    double sxy_ = 0.0;
};

/// Dirección del haz con uno de cada siete píxeles de la máscara, contados en orden de lectura.
double beam_angle(const BeamMask& beam)
{
    Moments m;
    int skip = 0;       // píxeles de la máscara que faltan hasta el siguiente que cuenta
    for (int y = beam.box.y; y < beam.box.br().y; ++y)
    {
        const std::uint8_t* row = beam.mask.ptr<std::uint8_t>(y);
        for (int x = beam.box.x; x < beam.box.br().x; ++x)
        {
            if (row[x] == 0) continue;
            if (skip == 0)
            {
                m.add(x, y);
                skip = 7;
            }
            --skip;
        }
    }
    return m.angle();
}

/// Segmentos del abanico, sin repetir: con 9 píxeles, varias orientaciones dan el mismo dibujo.
std::vector<cv::Mat> segments(double angle)
{
    std::vector<cv::Mat> out;
    for (const double d : kFan)
    {
        const double dx = std::cos(angle + d) * kSegmentHalf;
        const double dy = std::sin(angle + d) * kSegmentHalf;
        const auto at = [](double v) { return static_cast<int>(std::nearbyint(kSegmentHalf + v)); };
        cv::Mat s = cv::Mat::zeros(2 * kSegmentHalf + 1, 2 * kSegmentHalf + 1, CV_8UC1);
        cv::line(s, {at(-dx), at(-dy)}, {at(dx), at(dy)}, cv::Scalar(1));
        const bool seen = std::any_of(out.begin(), out.end(),
                                      [&s](const cv::Mat& o) { return cv::norm(o, s, cv::NORM_INF) == 0.0; });
        if (!seen) out.push_back(s);
    }
    return out;
}

/// Mediana del cielo con uno de cada 16 píxeles.
float sky_level(const cv::Mat& img) { return static_cast<float>(median(subsample(img, 4))); }

}   // namespace

bool BeamMask::present() const noexcept { return area >= kBeamArea; }

bool BeamMask::contains(int x, int y) const { return present() && mask.at<std::uint8_t>(y, x) != 0; }

cv::Mat subsample(const cv::Mat& img, int step)
{
    if (img.empty()) return {};
    CV_Assert(img.type() == CV_32FC1 && step > 0);
    cv::Mat out((img.rows + step - 1) / step, (img.cols + step - 1) / step, CV_32FC1);
    for (int y = 0; y < out.rows; ++y)
    {
        const float* src = img.ptr<float>(y * step);
        float* dst = out.ptr<float>(y);
        for (int x = 0; x < out.cols; ++x) dst[x] = src[x * step];
    }
    return out;
}

cv::Mat beam_mask_half(const cv::Mat& half)
{
    if (half.total() < static_cast<std::size_t>(kBeamArea / 4)) return {};
    const cv::Mat smooth = gaussian(half, kBeamSmooth);
    const float sky = static_cast<float>(percentile(smooth, 10.0));
    cv::Mat bright(smooth.size(), CV_8UC1);
    const float limit = sky + kBeamOverSky;
    for (int y = 0; y < smooth.rows; ++y)
    {
        const float* src = smooth.ptr<float>(y);
        std::uint8_t* dst = bright.ptr<std::uint8_t>(y);
        for (int x = 0; x < smooth.cols; ++x) dst[x] = src[x] > limit ? 255 : 0;
    }

    const Regions found = find_regions(bright, Connectivity::Four);
    const auto large = [](const Region& r) { return r.area >= kBeamArea / 4; };
    if (std::none_of(found.regions.begin(), found.regions.end(), large)) return {};

    // Se exige que sea alargada para no tomar por haz el resplandor de una estrella muy brillante.
    std::vector<Moments> moments(found.regions.size());
    for (const RegionRun& r : found.runs)
    {
        if (!large(found.regions[r.region])) continue;
        const float* row = smooth.ptr<float>(r.y);
        for (int x = r.x0; x < r.x1; ++x) moments[r.region].add(x, r.y, row[x] - sky);
    }
    cv::Mat mask = cv::Mat::zeros(smooth.size(), CV_8UC1);
    bool any = false;
    for (const RegionRun& r : found.runs)
    {
        if (!large(found.regions[r.region]) || !(moments[r.region].elongation() >= kBeamElongation)) continue;
        std::fill(mask.ptr<std::uint8_t>(r.y) + r.x0, mask.ptr<std::uint8_t>(r.y) + r.x1, std::uint8_t{255});
        any = true;
    }
    if (!any) return {};
    cv::dilate(mask, mask, cv::getStructuringElement(cv::MORPH_CROSS, {3, 3}), {-1, -1}, kBeamDilation);
    return mask;
}

BeamMask beam_mask(const cv::Mat& img)
{
    BeamMask out;
    const cv::Mat half = beam_mask_half(subsample(img, 2));
    if (half.empty()) return out;
    out.mask.create(img.size(), CV_8UC1);
    for (int y = 0; y < img.rows; ++y)
    {
        const std::uint8_t* src = half.ptr<std::uint8_t>(y / 2);
        std::uint8_t* dst = out.mask.ptr<std::uint8_t>(y);
        for (int x = 0; x < img.cols; ++x) dst[x] = src[x / 2];
    }
    out.area = cv::countNonZero(out.mask);
    out.box = cv::boundingRect(out.mask);
    return out;
}

cv::Mat beam_background(const cv::Mat& img, const BeamMask& beam)
{
    // La apertura en un píxel depende de los que están a menos de dos semisegmentos: con ese margen alrededor de la
    // caja sale lo mismo que con la imagen entera.
    const int margin = 2 * kSegmentHalf;
    const cv::Rect whole(0, 0, img.cols, img.rows);
    const cv::Rect area = (beam.box + cv::Size(2 * margin, 2 * margin) - cv::Point(margin, margin)) & whole;
    const cv::Mat src = img(area);
    cv::Mat best;
    for (const cv::Mat& segment : segments(beam_angle(beam)))
    {
        cv::Mat opened;
        cv::morphologyEx(src, opened, cv::MORPH_OPEN, segment, {-1, -1}, 1, cv::BORDER_REPLICATE | cv::BORDER_ISOLATED);
        if (best.empty()) best = opened;
        else cv::max(best, opened, best);
    }
    return best(beam.box - area.tl());
}

cv::Mat remove_beam(const cv::Mat& img, const BeamMask& beam)
{
    if (!beam.present()) return img;
    const cv::Mat opened = beam_background(img, beam);
    const float sky = sky_level(img);
    cv::Mat out = img.clone();
    for (int y = 0; y < beam.box.height; ++y)
    {
        const std::uint8_t* in = beam.mask.ptr<std::uint8_t>(beam.box.y + y) + beam.box.x;
        const float* back = opened.ptr<float>(y);
        float* dst = out.ptr<float>(beam.box.y + y) + beam.box.x;
        for (int x = 0; x < beam.box.width; ++x)
        {
            const float noise = std::sqrt((std::max(back[x], sky) + kReadVariance) / (sky + kReadVariance));
            const float flat = (dst[x] - back[x]) / noise + sky;
            dst[x] = in[x] != 0 ? flat : dst[x];
        }
    }
    return out;
}

std::optional<cv::Point2d> beam_tip(const cv::Mat& img, const BeamMask& beam)
{
    if (!beam.present()) return std::nullopt;
    const cv::Mat smooth = gaussian(img, 1.0);
    const double sky = sky_level(img);
    const auto limit = static_cast<float>(sky + 0.5 * (percentile(smooth, 99.0, beam.mask) - sky));
    cv::Mat core(img.size(), CV_8UC1);
    for (int y = 0; y < img.rows; ++y)
    {
        const float* src = smooth.ptr<float>(y);
        const std::uint8_t* in = beam.mask.ptr<std::uint8_t>(y);
        std::uint8_t* dst = core.ptr<std::uint8_t>(y);
        for (int x = 0; x < img.cols; ++x) dst[x] = src[x] > limit ? in[x] : 0;
    }
    const Regions found = find_regions(core, Connectivity::Four);
    const auto largest = std::max_element(found.regions.begin(), found.regions.end(),
                                          [](const Region& a, const Region& b) { return a.area < b.area; });
    if (largest == found.regions.end() || largest->area < kTipMinArea) return std::nullopt;
    const auto id = static_cast<std::size_t>(largest - found.regions.begin());

    std::vector<cv::Point> px;
    Moments m;
    for (const RegionRun& r : found.runs)
    {
        if (r.region != id) continue;
        for (int x = r.x0; x < r.x1; ++x)
        {
            px.emplace_back(x, r.y);
            m.add(x, r.y);
        }
    }
    const double ux = std::cos(m.angle());
    const double uy = std::sin(m.angle());

    // Posición a lo largo del eje (t) y a lo ancho (u).
    struct Range
    {
        double lo = std::numeric_limits<double>::infinity();
        double hi = -std::numeric_limits<double>::infinity();
        void add(double v)
        {
            lo = std::min(lo, v);
            hi = std::max(hi, v);
        }
    };
    const auto along = [ux, uy](cv::Point p) { return p.x * ux + p.y * uy; };
    Range t;
    for (const cv::Point& p : px) t.add(along(p));
    const double margin = 0.1 * (t.hi - t.lo);
    Range start;
    Range end;
    for (const cv::Point& p : px)
    {
        const double u = p.y * ux - p.x * uy;
        if (along(p) <= t.lo + margin) start.add(u);
        if (along(p) >= t.hi - margin) end.add(u);
    }
    const bool at_start = start.hi - start.lo <= end.hi - end.lo;
    double sx = 0.0;
    double sy = 0.0;
    int n = 0;
    for (const cv::Point& p : px)
    {
        if (at_start ? along(p) > t.lo + kTipLength : along(p) < t.hi - kTipLength) continue;
        sx += p.x;
        sy += p.y;
        ++n;
    }
    return cv::Point2d(sx / n, sy / n);
}

}   // namespace degoras::core::satellite
