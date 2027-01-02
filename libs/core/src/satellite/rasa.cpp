/// @file rasa.cpp
/// Método de la RASA (port de `satelite_orientado.py` sobre `satelite_estatico.py`): la montura sigue al satélite, así
/// que está casi quieto en el sensor y las estrellas se mueven. Se detecta sobre la mediana de los últimos fotogramas,
/// que las borra, y se mide en el fotograma actual.
///
/// Fallo conocido del prototipo: si el haz satura en su punta, un objeto situado ahí queda oculto.

// C++ INCLUDES
#include <algorithm>    // std::max, std::min, std::clamp, std::sort, std::any_of
#include <cmath>        // std::hypot, std::ceil, std::nearbyint
#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint16_t, std::uint32_t
#include <deque>        // std::deque
#include <future>       // std::async, std::future
#include <optional>     // std::optional
#include <utility>      // std::move
#include <vector>       // std::vector, std::erase_if

// OPENCV INCLUDES
#include <opencv2/core.hpp>     // cv::Mat, cv::Rect, cv::Point2d

// PROJECT INCLUDES
#include "satellite/image_ops.hpp"
#include "satellite/rasa.hpp"
#include "satellite/rasa_beam.hpp"
#include "satellite/rasa_field.hpp"

// NAMESPACES
namespace degoras::core::satellite
{

namespace
{

// Parámetros de `Config` que no se exponen en `RasaSatelliteConfig`.
constexpr int kCell = 128;                      // tam_celda
constexpr int kSmallArea = 200;                 // area_pequena
constexpr int kMaxArea = 12000;                 // max_area_compacto
constexpr double kMaxElongationSmall = 2.5;     // max_elongacion_pequena
constexpr double kMaxElongationLarge = 1.5;     // max_elongacion_grande
constexpr int kMaxSide = 150;                   // max_lado_compacto
constexpr double kMinSnrNow = 3.0;              // min_snr_actual
constexpr double kMaxJump = 6.0;                // max_salto_actual_px
constexpr double kMaxJumpInBeam = 3.0;          // max_salto_en_haz_px
constexpr double kMinNoise = 0.5;
constexpr std::size_t kShiftHistory = 5;        // desplazamientos del campo que se recuerdan
constexpr std::size_t kShiftMin = 3;            // los que hacen falta para saber cuál es el habitual
constexpr double kShiftJump = 10.0;             // salto_campo_px
constexpr double kShiftJumpRel = 0.25;          // salto_campo_rel

int round_even(double v) { return static_cast<int>(std::nearbyint(v)); }

double distance(cv::Point2d a, cv::Point2d b) { return std::hypot(a.x - b.x, a.y - b.y); }

/// Cuadrado de 5 × 5 alrededor de un píxel, recortado a la imagen.
cv::Rect around(const cv::Mat& img, int x, int y)
{
    return cv::Rect(x - 2, y - 2, 5, 5) & cv::Rect(0, 0, img.cols, img.rows);
}

double max_of(const cv::Mat& img)
{
    double top = 0.0;
    cv::minMaxLoc(img, nullptr, &top);
    return top;
}

/// Qué se considera compacto, es decir, posible satélite (`clasificar`). Las manchas pequeñas admiten más elongación
/// porque su forma es ruidosa.
bool compact(const Blob& b)
{
    const double limit = b.area <= kSmallArea ? kMaxElongationSmall : kMaxElongationLarge;
    return b.area <= kMaxArea && b.elongation <= limit && std::max(b.width, b.height) <= kMaxSide;
}

/// La mancha más cercana a `target` a no más de `reach`, o ninguna. Con empate, la primera.
std::optional<Blob> nearest(const std::vector<Blob>& blobs, cv::Point2d target, double reach)
{
    std::optional<Blob> best;
    for (const Blob& b : blobs)
    {
        const double d = distance({b.x, b.y}, target);
        if (d <= reach && (!best || d < distance({best->x, best->y}, target))) best = b;
    }
    return best;
}

/// Recorte de un fotograma de la ventana.
struct Entry
{
    cv::Mat raw;                    // CV_16UC1, sin corregir: para la saturación y el pico
    cv::Mat clean;                  // CV_32FC1 de 0 a 255, con los píxeles calientes corregidos
    std::uint32_t white = 65535;    // saturación, en la escala de `raw`
};

/// Imagen de objetivo quieto: lo que se mueve con el campo ha desaparecido.
struct Still
{
    cv::Mat image;
    BeamMask beam;
    std::vector<Blob> blobs;        // solo las que pueden ser el satélite
};

}   // namespace

struct RasaDetector::Impl
{
    explicit Impl(RasaSatelliteConfig config) : cfg(std::move(config)) {}

    void locate(const frame_source::Frame& frame, const cv::Mat& image);
    Entry crop(const frame_source::Frame& frame, const cv::Mat& image) const;
    Still analyse() const;
    bool manoeuvre(std::optional<cv::Point2d> shift);
    std::optional<Blob> acquire(std::vector<Blob> blobs, std::optional<cv::Point2d> tip) const;
    void miss(SatelliteDiagnostics& diagnostics);
    DetectionOutcome measure(const Blob& blob, SatelliteDiagnostics& diagnostics) const;
    DetectionOutcome detect(const frame_source::Frame& frame, SatelliteDiagnostics& diagnostics);

    std::size_t window_size() const { return static_cast<std::size_t>(std::max(1, cfg.median_frames)); }
    std::size_t window_min() const
    {
        return std::min(window_size(), static_cast<std::size_t>(std::max(1, cfg.min_frames)));
    }
    bool lost() const { return misses >= cfg.gate_misses; }

    RasaSatelliteConfig cfg;

    // Geometría de la serie, calculada con su primer fotograma. Todo lo demás va en coordenadas del recorte.
    cv::Rect roi;
    cv::Point2d centre;                         // centro de búsqueda, en píxeles del fotograma
    std::vector<cv::Point> hot;                 // píxeles calientes, en el recorte

    std::deque<Entry> window;
    std::optional<std::vector<cv::Point>> stars;
    std::deque<cv::Point2d> shifts;
    std::optional<cv::Point2d> position;        // última mancha elegida
    int hits = 0;
    int misses = 0;
    bool confirmed = false;
};

/// Recorte de trabajo, centro de búsqueda y píxeles calientes en la imagen de esta serie.
void RasaDetector::Impl::locate(const frame_source::Frame& frame, const cv::Mat& image)
{
    // SUPUESTO: `roi_start` está en píxeles del sensor y sobre la imagen ya volteada por la cámara, que es como se
    // midieron el centro de búsqueda y los píxeles calientes. Con sensor completo y el volteo habitual no hay duda; con
    // recorte y volteo, el origen no está confirmado (calibracion.md §5.2). Si la serie viene con otro volteo, no
    // se compensa.
    const int start_x = frame.series ? frame.series->roi_start_x : 0;
    const int start_y = frame.series ? frame.series->roi_start_y : 0;
    const double bin = frame.series ? std::max(1, frame.series->bin) : 1;
    const auto to_frame = [&](double x, double y)
    { return cv::Point2d((x + 0.5 - start_x) / bin - 0.5, (y + 0.5 - start_y) / bin - 0.5); };
    const auto inside = [&image](cv::Point2d p)
    { return p.x >= 0.0 && p.y >= 0.0 && p.x <= image.cols - 1 && p.y <= image.rows - 1; };

    centre = to_frame(cfg.search_x_px, cfg.search_y_px);
    if (!inside(centre)) centre = {(image.cols - 1) / 2.0, (image.rows - 1) / 2.0};
    const int half = std::clamp(cfg.roi_half_side, 1, std::max(image.cols, image.rows));
    roi = cv::Rect(round_even(centre.x) - half, round_even(centre.y) - half, 2 * half, 2 * half) &
          cv::Rect(0, 0, image.cols, image.rows);

    hot.clear();
    for (const auto& [x, y] : cfg.hot_pixels)
    {
        const cv::Point2d p = to_frame(x, y);
        if (!inside(p)) continue;
        const cv::Point q(round_even(p.x), round_even(p.y));
        if (roi.contains(q)) hot.push_back(q - roi.tl());
    }
}

/// Recorte del fotograma (`recortar_roi`) con los píxeles calientes corregidos (`corregir_calientes`).
Entry RasaDetector::Impl::crop(const frame_source::Frame& frame, const cv::Mat& image) const
{
    Entry e;
    e.raw = image(roi).clone();
    e.white = frame_source::to_scaled(frame, frame.white_level);
    e.clean.create(roi.size(), CV_32FC1);
    for (int y = 0; y < roi.height; ++y)
    {
        const std::uint16_t* src = e.raw.ptr<std::uint16_t>(y);
        float* dst = e.clean.ptr<float>(y);
        for (int x = 0; x < roi.width; ++x) dst[x] = static_cast<float>(src[x]) / 257.0F;
    }
    if (hot.empty()) return e;
    // Siempre a partir de los valores originales. En el borde del recorte la mediana puede ser de un número par de
    // vecinos y acabar en medio ADU; con PNG de 8 bits el prototipo la trunca y aquí no (diferencia ≤ 0,5 ADU).
    std::vector<float> fixed;
    for (const cv::Point& p : hot) fixed.push_back(static_cast<float>(median(e.clean(around(e.clean, p.x, p.y)))));
    for (std::size_t i = 0; i < hot.size(); ++i) e.clean.at<float>(hot[i]) = fixed[i];
    return e;
}

/// El campo se mueve de golpe de forma distinta a la habitual (`_es_maniobra`).
bool RasaDetector::Impl::manoeuvre(std::optional<cv::Point2d> shift)
{
    if (!shift) return false;
    std::optional<cv::Point2d> usual;
    if (shifts.size() >= kShiftMin)
    {
        const auto middle = [this](double cv::Point2d::* axis)
        {
            std::vector<double> v;
            for (const cv::Point2d& s : shifts) v.push_back(s.*axis);
            std::sort(v.begin(), v.end());
            return (v[(v.size() - 1) / 2] + v[v.size() / 2]) / 2.0;
        };
        usual = cv::Point2d(middle(&cv::Point2d::x), middle(&cv::Point2d::y));
    }
    shifts.push_back(*shift);
    if (shifts.size() > kShiftHistory) shifts.pop_front();
    if (!usual) return false;
    return distance(*shift, *usual) > std::max(kShiftJump, kShiftJumpRel * std::hypot(usual->x, usual->y));
}

/// Sin posición anterior (`seleccionar`): el objeto que está en la punta del haz, donde lo pone el ROA, y si no hay, el
/// más cercano al centro de búsqueda. Siempre dentro del radio de búsqueda.
std::optional<Blob> RasaDetector::Impl::acquire(std::vector<Blob> blobs, std::optional<cv::Point2d> tip) const
{
    const cv::Point2d search = centre - cv::Point2d(roi.tl());
    std::erase_if(blobs, [&](const Blob& b) { return distance({b.x, b.y}, search) > cfg.search_radius; });
    if (tip)
        if (const auto at_tip = nearest(blobs, *tip, cfg.beam_tip_gate)) return at_tip;
    return nearest(blobs, search, cfg.search_radius);
}

/// Ninguna mancha válida en este fotograma.
void RasaDetector::Impl::miss(SatelliteDiagnostics& diagnostics)
{
    if (!position) return;
    ++misses;
    if (!confirmed)
    {
        position.reset();
        hits = misses = 0;
        return;
    }
    diagnostics.gate_confirmed = !lost();
}

/// Mide la mancha elegida en el fotograma actual y decide si la medida es de fiar (`_resta_para_centroide`, `_dudoso`).
DetectionOutcome RasaDetector::Impl::measure(const Blob& blob, SatelliteDiagnostics& diagnostics) const
{
    const Entry& now = window.back();
    const cv::Mat flat = remove_beam(now.clean, beam_mask(now.clean));
    const cv::Mat diff = flat - background_noise(flat, kCell).background;
    const double noise = std::max(robust_sigma(subsample(diff, 4)), kMinNoise);

    // El radio de medida crece con el tamaño de la mancha (objetivos saturados).
    const int radius = std::max(5, static_cast<int>(std::ceil(0.6 * std::max(blob.width, blob.height))));
    cv::Point2d seed(blob.peak_x, blob.peak_y);
    if (blob.area > kSmallArea)
        seed = {std::nearbyint(blob.x + roi.x) - roi.x, std::nearbyint(blob.y + roi.y) - roi.y};
    const cv::Point2d p = centroid_window(diff, centroid_cog(diff, seed, radius), std::max(1.0, radius / 4.0));

    const cv::Rect patch = around(diff, round_even(p.x), round_even(p.y));
    if (patch.empty())
    {
        diagnostics.doubtful = true;
        return {};
    }
    // El objeto está en el haz si al quitarlo han cambiado los píxeles de alrededor: los restos arrastran el centroide
    // y se exige más.
    const bool touched = cv::norm(flat(patch), now.clean(patch), cv::NORM_INF) > 0.0;
    const double jump = std::max(touched ? kMaxJumpInBeam : kMaxJump, 0.5 * radius);
    if (distance(p, {blob.x, blob.y}) > jump || max_of(diff(patch)) < kMinSnrNow * noise)
    {
        diagnostics.doubtful = true;
        return {};
    }

    DetectionOutcome out;
    out.found = true;
    out.x_px = p.x + roi.x;
    out.y_px = p.y + roi.y;
    out.peak_adu = max_of(now.raw(patch));
    // Saturado si lo está en cualquier fotograma de la ventana, mirando los píxeles en bruto (`esta_saturado`).
    out.saturated = std::any_of(window.begin(), window.end(),
                                [&patch](const Entry& e) { return max_of(e.raw(patch)) >= e.white; });
    return out;
}

/// Mediana de la ventana y sus manchas compactas.
Still RasaDetector::Impl::analyse() const
{
    std::vector<cv::Mat> images;
    for (const Entry& e : window) images.push_back(e.clean);
    Still out;
    out.image = temporal_median(images);

    // Manchas compactas de la imagen quieta. Dentro del haz se exige más SNR (`quitar_manchas_flojas`).
    out.beam = beam_mask(out.image);
    BlobParams params;
    params.cell = kCell;
    params.k = cfg.k;
    out.blobs = detect_blobs(remove_beam(out.image, out.beam), params);
    std::erase_if(out.blobs, [&](const Blob& b)
                  { return !compact(b) || (b.snr < cfg.k_beam && out.beam.contains(b.peak_x, b.peak_y)); });
    return out;
}

DetectionOutcome RasaDetector::Impl::detect(const frame_source::Frame& frame, SatelliteDiagnostics& diagnostics)
{
    const cv::Mat image = frame.view();
    if (roi.empty()) locate(frame, image);
    window.push_back(crop(frame, image));
    if (window.size() > window_size()) window.pop_front();

    // El campo de estrellas recorre el fotograma completo y es lo más caro: se busca en otro hilo mientras se analiza
    // la ventana. Ninguna de las dos partes cambia el estado, así que si hay maniobra basta con tirar el análisis. Si
    // no se puede crear el hilo, la política por defecto de std::async lo calcula al pedir el resultado.
    std::future<std::vector<cv::Point>> field =
        std::async([&image, this] { return star_positions(image, centre, cfg.roi_half_side); });
    Still still;
    if (window.size() >= window_min()) still = analyse();
    std::vector<cv::Point> now = field.get();
    std::optional<cv::Point2d> shift;
    if (stars) shift = field_shift(*stars, now);
    stars = std::move(now);
    if (shift) diagnostics.field_shift = {shift->x, shift->y};

    diagnostics.hits = hits;
    if (manoeuvre(shift))
    {
        // No se mide: la mediana mezclaría dos campos. La ventana se vuelve a llenar con los fotogramas siguientes.
        window.clear();
        if (!confirmed)
        {
            position.reset();
            hits = 0;
        }
        diagnostics.hits = hits;
        diagnostics.manoeuvre = true;
        DetectionOutcome out;
        out.global_change = cfg.report_manoeuvre;
        return out;
    }
    if (window.size() < window_min()) return {};

    std::optional<cv::Point2d> tip;
    if (!position || lost()) tip = beam_tip(still.image, still.beam);
    std::optional<Blob> chosen = position ? nearest(still.blobs, *position, cfg.gate) : acquire(still.blobs, tip);
    if (!chosen && confirmed && lost())
    {
        // Perdido y aparece otro objeto lejos: se empieza de cero con él.
        chosen = acquire(still.blobs, tip);
        if (chosen)
        {
            hits = 0;
            confirmed = false;
        }
    }
    if (!chosen)
    {
        miss(diagnostics);
        diagnostics.hits = hits;
        return {};
    }

    // La puerta avanza aunque el centroide salga dudoso, como en el prototipo.
    position = cv::Point2d(chosen->x, chosen->y);
    ++hits;
    misses = 0;
    confirmed = confirmed || hits >= cfg.gate_hits;
    diagnostics.hits = hits;
    diagnostics.gate_confirmed = confirmed;
    diagnostics.snr = chosen->snr;
    diagnostics.in_beam = still.beam.contains(chosen->peak_x, chosen->peak_y);
    return measure(*chosen, diagnostics);
}

// ---------------------------------------------------------------------------------------------------------------------

RasaDetector::RasaDetector(RasaSatelliteConfig config) : impl_(std::make_unique<Impl>(std::move(config))) {}
RasaDetector::~RasaDetector() = default;

DetectionOutcome RasaDetector::detect(const frame_source::Frame& frame, SatelliteDiagnostics& diagnostics)
{
    diagnostics = {};
    return impl_->detect(frame, diagnostics);
}

void RasaDetector::reset() noexcept
{
    Impl& s = *impl_;
    s.roi = {};
    s.window.clear();
    s.stars.reset();
    s.shifts.clear();
    s.position.reset();
    s.hits = s.misses = 0;
    s.confirmed = false;
}

}   // namespace degoras::core::satellite
