/// @file image_ops.cpp
/// Implementación de las operaciones de imagen comunes a los detectores de satélite (issue #44). Port de
/// `prototypes/python/prototipo_satelite/satelite_estatico.py`; el contrato está en la cabecera.
///
/// Lo que no fija la cabecera:
///   - SUPUESTO: un NaN se propaga a la estadística que lo incluye, como en numpy. En `detect_blobs` eso deja sin
///     manchas la zona afectada, y los centroides devuelven la última posición válida (Python lanza una excepción).
///   - SUPUESTO: un tipo distinto de `CV_32FC1` o unos tamaños que no casan son errores de programación: `CV_Assert`.

// C++ INCLUDES
#include <algorithm>    // std::max, std::min, std::clamp, std::sort, std::nth_element, std::min_element
#include <array>        // std::array
#include <cmath>        // std::nearbyint, std::floor, std::ceil, std::sqrt, std::hypot, std::exp, std::isfinite
#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint8_t, std::uint64_t
#include <cstring>      // std::memcpy
#include <limits>       // std::numeric_limits
#include <utility>      // std::pair
#include <vector>       // std::vector

// OPENCV INCLUDES
#include <opencv2/imgproc.hpp>  // cv::sepFilter2D, cv::getGaussianKernel

// PROJECT INCLUDES
#include "image_ops.hpp"

// NAMESPACES
namespace degoras::core::satellite
{

namespace
{

constexpr float kMadToSigma = 1.4826F;
constexpr float kMinSigma = 0.5F;       ///< Ruido mínimo de `detect_blobs`.
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

// ---------------------------------------------------------------------------------------------------------------------
// Estadísticas de orden

/// Memoria de trabajo que se reutiliza de una celda a otra.
struct Scratch
{
    std::vector<float> values;
    std::vector<float> near;
};

bool has_nan(const std::vector<float>& v)
{
    int found = 0;
    for (const float x : v) found |= static_cast<int>(x != x);
    return found != 0;
}

/// Elementos de orden k y k+1 (el mismo si k es el último) de `v`, que queda desordenado. Exige k < v.size() y sin NaN.
///
/// Es un nth_element precedido de una criba: una muestra acota el valor buscado y solo se ordena lo que cae dentro de
/// la cota. El resultado es exacto: si la cota no contiene los dos elementos, se hace sobre todos.
std::pair<float, float> order_pair(std::vector<float>& v, std::size_t k, std::vector<float>& near)
{
    constexpr std::size_t kSample = 512;
    constexpr std::size_t kMargin = 40;     // casi 4 sigmas del orden en una muestra de 512
    const std::size_t n = v.size();
    const std::size_t k2 = std::min(k + 1, n - 1);

    const auto select = [](float* data, std::size_t size, std::size_t a, std::size_t b)
    {
        std::nth_element(data, data + a, data + size);
        return std::pair{data[a], a == b ? data[a] : *std::min_element(data + b, data + size)};
    };

    if (n >= 8 * kSample)
    {
        std::array<float, kSample> sample;
        for (std::size_t i = 0; i < kSample; ++i) sample[i] = v[i * n / kSample];
        std::sort(sample.begin(), sample.end());
        const std::size_t pos = k * kSample / n;
        const float lo = pos >= kMargin ? sample[pos - kMargin] : -std::numeric_limits<float>::infinity();
        const float hi = pos + kMargin < kSample ? sample[pos + kMargin] : std::numeric_limits<float>::infinity();

        near.resize(n);
        std::size_t below = 0;
        std::size_t inside = 0;
        for (const float x : v)
        {
            near[inside] = x;
            inside += static_cast<std::size_t>((x >= lo) & (x <= hi));
            below += static_cast<std::size_t>(x < lo);
        }
        if (k >= below && k2 < below + inside)
        {
            if (lo == hi) return {lo, lo};
            return select(near.data(), inside, k - below, k2 - below);
        }
    }
    return select(v.data(), n, k, k2);
}

/// Mediana como numpy.median: NaN si hay alguno. Exige un vector no vacío; lo deja desordenado.
float median_of(std::vector<float>& v, std::vector<float>& near)
{
    if (has_nan(v)) return kNaN;
    const std::size_t n = v.size();
    const auto [a, b] = order_pair(v, (n - 1) / 2, near);
    return n % 2 == 1 ? a : (a + b) / 2.0F;
}

/// Desviación absoluta mediana respecto a `center`, sin escalar. Deja `v` con las desviaciones.
float mad_of(std::vector<float>& v, float center, std::vector<float>& near)
{
    for (float& x : v) x = std::abs(x - center);
    return median_of(v, near);
}

/// Copia a `out` los elementos de `img` (los de la máscara, si la hay).
void gather(const cv::Mat& img, const cv::Mat& mask, std::vector<float>& out)
{
    out.clear();
    if (img.empty()) return;
    CV_Assert(img.type() == CV_32FC1);
    CV_Assert(mask.empty() || (mask.type() == CV_8UC1 && mask.size() == img.size()));
    out.reserve(img.total());
    for (int y = 0; y < img.rows; ++y)
    {
        const float* row = img.ptr<float>(y);
        if (mask.empty())
        {
            out.insert(out.end(), row, row + img.cols);
            continue;
        }
        const std::uint8_t* use = mask.ptr<std::uint8_t>(y);
        for (int x = 0; x < img.cols; ++x)
            if (use[x] != 0) out.push_back(row[x]);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Fondo y ruido por celdas

/// Bordes de las celdas de un eje: np.linspace(0, size, n + 1).astype(int).
std::vector<int> cell_edges(int size, int cell)
{
    const int n = std::max(1, size / cell);
    const double step = static_cast<double>(size) / n;
    std::vector<int> edges(static_cast<std::size_t>(n) + 1);
    for (int i = 0; i < n; ++i) edges[static_cast<std::size_t>(i)] = static_cast<int>(i * step);
    edges.back() = size;
    return edges;
}

/// Posición de un píxel entre dos celdas: valor = celda[i0] + t · (celda[i1] − celda[i0]).
struct Lerp
{
    int i0;
    int i1;
    float t;
};

/// Posiciones de un eje de `size` píxeles sobre `cells` celdas: centros alineados y borde repetido.
std::vector<Lerp> lerp_axis(int size, int cells)
{
    std::vector<Lerp> out(static_cast<std::size_t>(size));
    const double scale = static_cast<double>(cells) / size;
    for (int i = 0; i < size; ++i)
    {
        const double pos = std::clamp((i + 0.5) * scale - 0.5, 0.0, static_cast<double>(cells - 1));
        const int i0 = static_cast<int>(pos);
        out[static_cast<std::size_t>(i)] = {i0, std::min(i0 + 1, cells - 1), static_cast<float>(pos - i0)};
    }
    return out;
}

/// Amplía el mapa de celdas al tamaño de la imagen, como ndimage.zoom(order=1, mode="nearest", grid_mode=True).
///
/// No se usa cv::resize porque no conserva exactamente un mapa constante: deja restos de 1e-5 ADU, que en una imagen
/// sin ruido son la única señal y se llevan el centroide varios píxeles.
cv::Mat enlarge(const cv::Mat& cells, cv::Size size)
{
    const std::vector<Lerp> xs = lerp_axis(size.width, cells.cols);
    const std::vector<Lerp> ys = lerp_axis(size.height, cells.rows);
    cv::Mat wide(cells.rows, size.width, CV_32FC1);
    for (int y = 0; y < cells.rows; ++y)
    {
        const float* src = cells.ptr<float>(y);
        float* dst = wide.ptr<float>(y);
        for (int x = 0; x < size.width; ++x)
        {
            const Lerp& l = xs[static_cast<std::size_t>(x)];
            dst[x] = src[l.i0] + l.t * (src[l.i1] - src[l.i0]);
        }
    }
    cv::Mat out(size, CV_32FC1);
    for (int y = 0; y < size.height; ++y)
    {
        const Lerp& l = ys[static_cast<std::size_t>(y)];
        const float* a = wide.ptr<float>(l.i0);
        const float* b = wide.ptr<float>(l.i1);
        const float t = l.t;
        float* dst = out.ptr<float>(y);
        for (int x = 0; x < size.width; ++x) dst[x] = a[x] + t * (b[x] - a[x]);
    }
    return out;
}

/// Mapas de fondo y de ruido; los que no se piden (`nullptr`) no se calculan.
void cell_maps(const cv::Mat& img, int cell, cv::Mat* background, cv::Mat* sigma)
{
    CV_Assert(img.type() == CV_32FC1 && cell > 0);
    const std::vector<int> ys = cell_edges(img.rows, cell);
    const std::vector<int> xs = cell_edges(img.cols, cell);
    cv::Mat medians(static_cast<int>(ys.size()) - 1, static_cast<int>(xs.size()) - 1, CV_32FC1);
    cv::Mat sigmas(medians.size(), CV_32FC1);
    Scratch tmp;
    for (int i = 0; i < medians.rows; ++i)
    {
        const cv::Range rows(ys[static_cast<std::size_t>(i)], ys[static_cast<std::size_t>(i) + 1]);
        for (int j = 0; j < medians.cols; ++j)
        {
            const cv::Range cols(xs[static_cast<std::size_t>(j)], xs[static_cast<std::size_t>(j) + 1]);
            gather(img(rows, cols), cv::Mat(), tmp.values);
            const float med = median_of(tmp.values, tmp.near);
            medians.at<float>(i, j) = med;
            if (sigma != nullptr) sigmas.at<float>(i, j) = kMadToSigma * mad_of(tmp.values, med, tmp.near);
        }
    }
    if (background != nullptr) *background = enlarge(medians, img.size());
    if (sigma != nullptr) *sigma = enlarge(sigmas, img.size());
}

// ---------------------------------------------------------------------------------------------------------------------
// Manchas conexas

/// Tramo horizontal [x0, x1) de píxeles por encima del umbral. `parent` enlaza los de una misma mancha.
struct Run
{
    int y;
    int x0;
    int x1;
    std::size_t parent;
};

std::size_t find_root(std::vector<Run>& runs, std::size_t i)
{
    while (runs[i].parent != i)
    {
        runs[i].parent = runs[runs[i].parent].parent;
        i = runs[i].parent;
    }
    return i;
}

/// Une los tramos de dos filas seguidas que se tocan (conectividad 8). La raíz es siempre el tramo más antiguo, así que
/// el orden de las raíces es el del primer píxel de cada mancha, como en ndimage.label.
void join_rows(std::vector<Run>& runs, std::size_t prev, std::size_t cur)
{
    std::size_t a = prev;
    std::size_t b = cur;
    while (a < cur && b < runs.size())
    {
        if (runs[a].x0 <= runs[b].x1 && runs[b].x0 <= runs[a].x1)
        {
            const std::size_t ra = find_root(runs, a);
            const std::size_t rb = find_root(runs, b);
            runs[std::max(ra, rb)].parent = std::min(ra, rb);
        }
        if (runs[a].x1 < runs[b].x1) ++a;
        else ++b;
    }
}

/// Tramos de `smooth` > k · max(sigma, mínimo), en orden de lectura y ya enlazados.
std::vector<Run> threshold_runs(const cv::Mat& smooth, const cv::Mat& sigma, float k)
{
    std::vector<Run> runs;
    std::vector<std::uint8_t> above(static_cast<std::size_t>(smooth.cols));
    std::size_t prev = 0;
    for (int y = 0; y < smooth.rows; ++y)
    {
        const float* s = smooth.ptr<float>(y);
        const float* n = sigma.ptr<float>(y);
        // Escrito para que un NaN en sigma se conserve y la comparación dé falso.
        for (int x = 0; x < smooth.cols; ++x)
            above[static_cast<std::size_t>(x)] = s[x] > k * (n[x] < kMinSigma ? kMinSigma : n[x]) ? 1 : 0;

        const std::size_t cur = runs.size();
        int x = 0;
        while (x < smooth.cols)
        {
            std::uint64_t eight = 1;
            if (x + 8 <= smooth.cols) std::memcpy(&eight, above.data() + x, sizeof(eight));
            if (eight == 0)
            {
                x += 8;
                continue;
            }
            if (above[static_cast<std::size_t>(x)] == 0)
            {
                ++x;
                continue;
            }
            const int x0 = x;
            while (x < smooth.cols && above[static_cast<std::size_t>(x)] != 0) ++x;
            runs.push_back({y, x0, x, runs.size()});
        }
        join_rows(runs, prev, cur);
        prev = cur;
    }
    return runs;
}

/// Mide una mancha. Devuelve falso si no tiene flujo (o si no es finito).
bool measure(const std::vector<Run>& runs, const cv::Mat& diff, const cv::Mat& smooth, const cv::Mat& sigma, Blob& out)
{
    const auto weight = [](float v) { return v > 0.0F ? static_cast<double>(v) : 0.0; };

    double total = 0.0;
    double sx = 0.0;
    double sy = 0.0;
    float peak = -std::numeric_limits<float>::infinity();
    float peak_smooth = -std::numeric_limits<float>::infinity();
    for (const Run& r : runs)
    {
        const float* d = diff.ptr<float>(r.y);
        const float* s = smooth.ptr<float>(r.y);
        for (int x = r.x0; x < r.x1; ++x)
        {
            const double w = weight(d[x]);
            total += w;
            sx += w * x;
            sy += w * r.y;
            peak_smooth = std::max(peak_smooth, s[x]);
            if (d[x] > peak)    // estricto: con empate, el primero en orden de lectura (np.argmax)
            {
                peak = d[x];
                out.peak_x = x;
                out.peak_y = r.y;
            }
        }
    }
    if (!(total > 0.0) || !std::isfinite(total)) return false;
    out.x = sx / total;
    out.y = sy / total;
    out.flux = total;

    // Momentos de segundo orden. El 1/12 es la varianza de un píxel: evita dividir por cero en manchas de una fila.
    double mxx = 0.0;
    double myy = 0.0;
    double mxy = 0.0;
    for (const Run& r : runs)
    {
        const float* d = diff.ptr<float>(r.y);
        const double dy = r.y - out.y;
        for (int x = r.x0; x < r.x1; ++x)
        {
            const double w = weight(d[x]);
            const double dx = x - out.x;
            mxx += w * dx * dx;
            myy += w * dy * dy;
            mxy += w * dx * dy;
        }
    }
    constexpr double kPixelVariance = 1.0 / 12.0;
    mxx = mxx / total + kPixelVariance;
    myy = myy / total + kPixelVariance;
    mxy /= total;
    const double mean = (mxx + myy) / 2.0;
    const double half = std::hypot((mxx - myy) / 2.0, mxy);
    out.elongation = std::sqrt((mean + half) / std::max(mean - half, kPixelVariance));
    out.snr = static_cast<double>(peak_smooth) / std::max(sigma.at<float>(out.peak_y, out.peak_x), kMinSigma);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Centroides

/// Ventana cuadrada alrededor de una posición, recortada a la imagen. Puede quedar vacía.
struct Window
{
    int x0;
    int y0;
    int x1;
    int y1;
};

/// Si la posición se puede redondear a entero con margen para el radio.
bool usable(cv::Point2d p) noexcept { return std::abs(p.x) < 1e9 && std::abs(p.y) < 1e9; }

Window window_around(const cv::Mat& img, cv::Point2d p, int radius)
{
    const int ix = static_cast<int>(std::nearbyint(p.x));
    const int iy = static_cast<int>(std::nearbyint(p.y));
    return {std::max(0, ix - radius), std::max(0, iy - radius),
            std::min(img.cols, ix + radius + 1), std::min(img.rows, iy + radius + 1)};
}

/// Tope del radio, para que `ix + radius` no se desborde.
constexpr int kMaxRadius = 1 << 20;

}   // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Estadísticas

double median(const cv::Mat& img, const cv::Mat& mask)
{
    Scratch tmp;
    gather(img, mask, tmp.values);
    return tmp.values.empty() ? 0.0 : static_cast<double>(median_of(tmp.values, tmp.near));
}

double robust_sigma(const cv::Mat& img, const cv::Mat& mask)
{
    Scratch tmp;
    gather(img, mask, tmp.values);
    if (tmp.values.empty()) return 0.0;
    const float med = median_of(tmp.values, tmp.near);
    return 1.4826 * static_cast<double>(mad_of(tmp.values, med, tmp.near));
}

double percentile(const cv::Mat& img, double p, const cv::Mat& mask)
{
    Scratch tmp;
    gather(img, mask, tmp.values);
    if (tmp.values.empty()) return 0.0;
    if (has_nan(tmp.values)) return kNaN;
    const double rank = std::clamp(p, 0.0, 100.0) / 100.0 * static_cast<double>(tmp.values.size() - 1);
    const double whole = std::floor(rank);
    const auto [a, b] = order_pair(tmp.values, static_cast<std::size_t>(whole), tmp.near);
    if (a == b) return a;   // también evita inf - inf
    return a + (rank - whole) * (static_cast<double>(b) - static_cast<double>(a));
}

// ---------------------------------------------------------------------------------------------------------------------
// Imágenes

cv::Mat gaussian(const cv::Mat& img, double sigma)
{
    if (img.empty()) return {};
    CV_Assert(img.type() == CV_32FC1);
    if (!(sigma > 1e-15)) return img.clone();   // como SciPy
    const int radius = static_cast<int>(4.0 * sigma + 0.5);
    const cv::Mat kernel = cv::getGaussianKernel(2 * radius + 1, sigma, CV_32F);
    cv::Mat out;
    // ISOLATED: si `img` es un recorte, OpenCV leería los píxeles de fuera en lugar de reflejar el borde.
    cv::sepFilter2D(img, out, CV_32F, kernel, kernel, cv::Point(-1, -1), 0.0, cv::BORDER_REFLECT | cv::BORDER_ISOLATED);
    return out;
}

BackgroundNoise background_noise(const cv::Mat& img, int cell)
{
    BackgroundNoise out;
    if (!img.empty()) cell_maps(img, cell, &out.background, &out.sigma);
    return out;
}

cv::Mat temporal_median(const std::vector<cv::Mat>& images)
{
    if (images.empty() || images.front().empty()) return {};
    const cv::Size size = images.front().size();
    for (const cv::Mat& m : images) CV_Assert(m.type() == CV_32FC1 && m.size() == size);

    // Se ordena a la vez un bloque de píxeles con intercambios fijos (red de ordenación par-impar): sin saltos, el
    // compilador lo vectoriza.
    constexpr int kBlock = 1024;
    const std::size_t n = images.size();
    std::vector<float> lanes(n * kBlock);
    std::vector<std::uint8_t> bad(kBlock);
    const auto lane = [&lanes](std::size_t i) { return lanes.data() + i * kBlock; };

    cv::Mat out(size, CV_32FC1);
    for (int y = 0; y < size.height; ++y)
    {
        for (int x0 = 0; x0 < size.width; x0 += kBlock)
        {
            const int len = std::min(kBlock, size.width - x0);
            int any_bad = 0;
            for (std::size_t i = 0; i < n; ++i)
            {
                float* dst = lane(i);
                std::memcpy(dst, images[i].ptr<float>(y) + x0, static_cast<std::size_t>(len) * sizeof(float));
                for (int x = 0; x < len; ++x) any_bad |= static_cast<int>(dst[x] != dst[x]);
            }
            if (any_bad != 0)
            {
                std::fill(bad.begin(), bad.end(), std::uint8_t{0});
                for (std::size_t i = 0; i < n; ++i)
                    for (int x = 0; x < len; ++x)
                        if (std::isnan(lane(i)[x])) bad[static_cast<std::size_t>(x)] = 1;
            }
            for (std::size_t pass = 0; pass < n; ++pass)
            {
                for (std::size_t i = pass % 2; i + 1 < n; i += 2)
                {
                    float* lo = lane(i);
                    float* hi = lane(i + 1);
                    for (int x = 0; x < len; ++x)
                    {
                        const float a = lo[x];
                        const float b = hi[x];
                        lo[x] = b < a ? b : a;
                        hi[x] = b < a ? a : b;
                    }
                }
            }
            float* dst = out.ptr<float>(y) + x0;
            const float* a = lane((n - 1) / 2);
            const float* b = lane(n / 2);
            if (n % 2 == 1) std::memcpy(dst, a, static_cast<std::size_t>(len) * sizeof(float));
            else for (int x = 0; x < len; ++x) dst[x] = (a[x] + b[x]) / 2.0F;
            if (any_bad != 0)
                for (int x = 0; x < len; ++x)
                    if (bad[static_cast<std::size_t>(x)] != 0) dst[x] = kNaN;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------------
// Detección

std::vector<Blob> detect_blobs(const cv::Mat& img, const BlobParams& params, const cv::Mat& background)
{
    if (img.empty()) return {};
    cv::Mat bg = background;
    if (bg.empty()) cell_maps(img, params.cell, &bg, nullptr);
    CV_Assert(bg.type() == CV_32FC1 && bg.size() == img.size());

    cv::Mat diff;
    cv::subtract(img, bg, diff);
    const cv::Mat smooth = gaussian(diff, params.smooth_sigma);
    // El ruido se mide sobre la imagen ya suavizada: es la que se compara con el umbral.
    cv::Mat sigma;
    cell_maps(smooth, params.cell, nullptr, &sigma);

    std::vector<Run> runs = threshold_runs(smooth, sigma, static_cast<float>(params.k));

    // Tramos de cada mancha, en orden de lectura; las manchas, en el de su primer píxel.
    std::vector<std::vector<Run>> groups;
    std::vector<std::size_t> group_of(runs.size());
    for (std::size_t i = 0; i < runs.size(); ++i)
    {
        const std::size_t root = find_root(runs, i);
        if (root == i)
        {
            group_of[i] = groups.size();
            groups.emplace_back();
        }
        groups[group_of[root]].push_back(runs[i]);
    }

    std::vector<Blob> blobs;
    for (const std::vector<Run>& group : groups)
    {
        Blob b;
        int x0 = img.cols;
        int x1 = 0;
        for (const Run& r : group)
        {
            b.area += r.x1 - r.x0;
            x0 = std::min(x0, r.x0);
            x1 = std::max(x1, r.x1);
        }
        if (b.area < params.min_area) continue;
        b.width = x1 - x0;
        b.height = group.back().y - group.front().y + 1;
        if (measure(group, diff, smooth, sigma, b)) blobs.push_back(b);
    }
    return blobs;
}

// ---------------------------------------------------------------------------------------------------------------------
// Centroides

cv::Point2d centroid_cog(const cv::Mat& img, cv::Point2d seed, int radius)
{
    if (img.empty()) return seed;
    CV_Assert(img.type() == CV_32FC1);
    radius = std::min(radius, kMaxRadius);
    const double r2 = static_cast<double>(radius) * radius;
    cv::Point2d p = seed;
    for (int lap = 0; lap < 3 && usable(p); ++lap)
    {
        const Window win = window_around(img, p, radius);
        double s = 0.0;
        double sx = 0.0;
        double sy = 0.0;
        for (int y = win.y0; y < win.y1; ++y)
        {
            const float* row = img.ptr<float>(y);
            const double dy2 = (y - p.y) * (y - p.y);
            for (int x = win.x0; x < win.x1; ++x)
            {
                if ((x - p.x) * (x - p.x) + dy2 > r2 || row[x] <= 0.0F) continue;
                s += row[x];
                sx += static_cast<double>(row[x]) * x;
                sy += static_cast<double>(row[x]) * y;
            }
        }
        if (!(s > 0.0) || !std::isfinite(s)) break;
        p = {sx / s, sy / s};
    }
    return p;
}

cv::Point2d centroid_window(const cv::Mat& img, cv::Point2d seed, double sigma)
{
    if (img.empty() || !(sigma > 0.0) || !usable(seed)) return seed;
    CV_Assert(img.type() == CV_32FC1);
    const int radius = std::max(3, static_cast<int>(std::min(std::ceil(4.0 * sigma), double{kMaxRadius})));
    const double scale = -1.0 / (2.0 * sigma * sigma);
    std::vector<double> gx;     // la ventana es separable: exp(dx²) · exp(dy²)
    cv::Point2d p = seed;
    for (int lap = 0; lap < 20; ++lap)
    {
        const Window win = window_around(img, p, radius);
        if (win.x1 <= win.x0 || win.y1 <= win.y0) break;
        gx.resize(static_cast<std::size_t>(win.x1 - win.x0));
        for (int x = win.x0; x < win.x1; ++x)
            gx[static_cast<std::size_t>(x - win.x0)] = std::exp(scale * (x - p.x) * (x - p.x));

        double s = 0.0;
        double sx = 0.0;
        double sy = 0.0;
        for (int y = win.y0; y < win.y1; ++y)
        {
            const float* row = img.ptr<float>(y);
            const double dy = y - p.y;
            const double gy = std::exp(scale * dy * dy);
            for (int x = win.x0; x < win.x1; ++x)
            {
                if (row[x] <= 0.0F) continue;
                const double w = row[x] * gx[static_cast<std::size_t>(x - win.x0)] * gy;
                s += w;
                sx += w * (x - p.x);
                sy += w * dy;
            }
        }
        if (!(s > 0.0) || !std::isfinite(s)) break;
        const cv::Point2d step(2.0 * sx / s, 2.0 * sy / s);
        p += step;
        if (std::hypot(p.x - seed.x, p.y - seed.y) > 3.0) return seed;     // se ha escapado hacia un vecino
        if (std::hypot(step.x, step.y) < 1e-3) break;
    }
    return p;
}

}   // namespace degoras::core::satellite
