// Enlace de la calibración con una serie y conversión píxel -> cielo (docs/diseno/calibracion.md).
// Ninguna función pública lanza: cada una lleva su barrera try/catch (D12).

// C++ INCLUDES
#include <cmath>        // std::isfinite, std::cos, std::sin, std::hypot, std::sqrt
#include <limits>       // std::numeric_limits
#include <optional>     // std::optional
#include <string>       // std::string
#include <string_view>  // std::string_view
#include <utility>      // std::move
#include <vector>       // std::vector

// PROJECT INCLUDES
#include "degoras/calibration/bind.hpp"

// NAMESPACES
namespace degoras::calibration
{

namespace
{

constexpr double kPi = 3.14159265358979323846;
constexpr std::string_view kSensorCenter = "sensor_center";
constexpr std::string_view kFrameCenter = "frame_center";
constexpr double kDefaultMaxElevationDeg = 85.0;

// Margen para comparar elevaciones en radianes: 85° pasado a radianes y de vuelta no vuelve exacto, y el umbral es
// inclusivo (§13). 1e-12 rad es ~2e-7″, muy por debajo de cualquier elevación real.
constexpr double kAngleEps = 1e-12;

// Por debajo de este cos(El) no se divide: dAz saldría de un valor casi cero.
constexpr double kMinCosEl = 1e-9;

/// Posición de una referencia en píxeles del fotograma COMPLETO (antes de reducir).
struct FramePoint
{
    double x = 0.0;
    double y = 0.0;
};

/// ¿Cabe el recorte (StartX/StartY y tamaño del fotograma) en el sensor de la calibración? (§5.1, §12)
bool crop_fits(const frame_source::SeriesInfo& s, const CameraCalibration& cal)
{
    if (s.roi_start_x < 0 || s.roi_start_y < 0 || s.width <= 0 || s.height <= 0)
        return false;
    return static_cast<long long>(s.roi_start_x) + s.width <= cal.sensor_width_px &&
           static_cast<long long>(s.roi_start_y) + s.height <= cal.sensor_height_px;
}

/// Reducción por k (§6.1): p_k = (p + 0,5) / k - 0,5.
double reduce(double p, int k) { return (p + 0.5) / static_cast<double>(k) - 0.5; }

/// Fija la referencia a partir de un punto en píxeles del fotograma completo.
void set_reference_full(BoundCalibration& out, std::string name, FramePoint p, ParamStatus status,
                        ReferenceOrigin origin)
{
    out.reference_name = std::move(name);
    out.reference_status = status;
    out.reference_origin = origin;
    out.ref_x_px = reduce(p.x, out.reduction_k);
    out.ref_y_px = reduce(p.y, out.reduction_k);
}

/// frame_center: centro del fotograma entregado (§4.2).
void set_frame_center(BoundCalibration& out, const frame_source::SeriesInfo& s)
{
    set_reference_full(out, std::string(kFrameCenter),
                       {(static_cast<double>(s.width) - 1.0) / 2.0, (static_cast<double>(s.height) - 1.0) / 2.0},
                       ParamStatus::Confirmed, ReferenceOrigin::Derived);
}

/// ¿Cae el punto (en píxeles del fotograma completo) fuera del fotograma? El borde está en -0,5 y w-0,5 (centro de
/// píxel, §4).
bool outside_frame(FramePoint p, const frame_source::SeriesInfo& s)
{
    return p.x < -0.5 || p.x > static_cast<double>(s.width) - 0.5 || p.y < -0.5 ||
           p.y > static_cast<double>(s.height) - 0.5;
}

/// Inversa de §2.2 sobre un modelo (§4.4): (dAz·cos El, dEl) en arcsec -> (dx, dy) en píxeles; dy > 0 hacia abajo.
/// Vacía si el modelo no tiene escala válida o si algo no es finito.
std::optional<std::pair<double, double>> invert_model(const dpot::pointing::CameraModel& m, double a, double e)
{
    if (!std::isfinite(a) || !std::isfinite(e) || !std::isfinite(m.arcsecPerPixel) || !(m.arcsecPerPixel > 0.0) ||
        !std::isfinite(m.rollDeg))
        return std::nullopt;
    const double r = m.rollDeg * kPi / 180.0;
    const double ux = a * std::cos(r) - e * std::sin(r);
    const double uy = a * std::sin(r) + e * std::cos(r);
    const double dx = (m.mirrored ? -ux : ux) / m.arcsecPerPixel;
    const double dy = -uy / m.arcsecPerPixel;
    if (!std::isfinite(dx) || !std::isfinite(dy))
        return std::nullopt;
    return std::make_pair(dx, dy);
}

/// Desplaza `sensor` (receiver_axis, en píxeles de sensor completo) al centro del C-SPAD (§4.4): eje + offset
/// convertido con la inversa de §2.2 y la escala, el giro y el espejo de la cámara SIN reducir (la reducción se aplica
/// después, como a cualquier punto). Devuelve false si el offset no es utilizable (el punto queda como error de
/// configuración, con su motivo). `session` indica que el offset salió de la sesión.
bool apply_cspad_offset(BoundCalibration& out, const CameraCalibration& cal, const BindOptions& options,
                        FramePoint& sensor, bool& session)
{
    session = false;
    double daz = 0.0, del = 0.0;
    if (options.cspad_offset_arcsec)
    {
        if (!cal.cspad)
        {
            // SUPUESTO: sin bloque cspad la cámara no tiene C-SPAD: receiver_axis es el eje tal cual y el offset de la
            // sesión se ignora con un aviso.
            out.warnings.push_back("la cámara no tiene bloque cspad: se ignora el offset del C-SPAD de la sesión");
            return true;
        }
        daz = options.cspad_offset_arcsec->first;
        del = options.cspad_offset_arcsec->second;
        session = true;
    }
    else if (cal.cspad)
    {
        daz = cal.cspad->offset_daz_cos_el_arcsec;
        del = cal.cspad->offset_del_arcsec;
    }
    else
        return true;

    if (!std::isfinite(daz) || !std::isfinite(del))
    {
        out.reasons.push_back("el offset del C-SPAD no es finito");
        return false;
    }
    if (daz == 0.0 && del == 0.0)
        return true;   // sin offset no cambia nada respecto a lo aprobado (centro del sensor)

    dpot::pointing::CameraModel m;
    m.arcsecPerPixel = cal.arcsec_per_px.value;
    m.rollDeg = cal.roll_deg.value;
    m.mirrored = cal.mirrored;
    const auto d = invert_model(m, daz, del);
    if (!d)
    {
        out.reasons.push_back("no se puede convertir el offset del C-SPAD a píxeles");
        return false;
    }
    sensor.x += d->first;
    sensor.y += d->second;
    return true;
}

/// El punto manual está ya en píxeles del fotograma tal como lo ve el centroide (reducido si hay reducción).
bool set_manual(BoundCalibration& out, const BindOptions& options)
{
    const auto& m = *options.manual_reference;
    if (!std::isfinite(m.first) || !std::isfinite(m.second))
        return false;
    out.reference_name = "manual";
    out.reference_status = ParamStatus::Assumed;   // SUPUESTO: no es una medida de la calibración
    out.reference_origin = ReferenceOrigin::Manual;
    out.ref_x_px = m.first;
    out.ref_y_px = m.second;
    return true;
}

/// Resuelve la referencia de una cámara con calibración. Si el punto pedido no se puede usar, `unusable` queda a true
/// cuando es un error de configuración (no existe, unknown o no finito); en cualquier caso de fallback deja
/// frame_center, el motivo o el aviso y `reference_requested`.
void resolve_reference(BoundCalibration& out, const CameraCalibration& cal, const frame_source::SeriesInfo& s,
                       const BindOptions& options, bool crop_ok, bool& unusable)
{
    unusable = false;
    if (options.manual_reference)
    {
        if (set_manual(out, options))
            return;
        unusable = true;
        out.reference_requested = "manual";
        out.reasons.push_back("el punto manual no es finito");
        set_frame_center(out, s);
        return;
    }

    const std::string name = options.reference.empty() ? cal.default_reference : options.reference;

    if (name == kFrameCenter)
    {
        set_frame_center(out, s);
        return;
    }

    // Posición y estado del punto en píxeles de SENSOR completo.
    FramePoint sensor{(static_cast<double>(cal.sensor_width_px) - 1.0) / 2.0,
                      (static_cast<double>(cal.sensor_height_px) - 1.0) / 2.0};
    ParamStatus status = ParamStatus::Confirmed;
    ReferenceOrigin origin = ReferenceOrigin::Derived;

    if (name != kSensorCenter)
    {
        const auto it = cal.reference_points.find(name);
        if (it == cal.reference_points.end())
        {
            unusable = true;
            out.reasons.push_back("el punto de referencia '" + name + "' no existe en la calibración");
        }
        else if (!it->second.usable())
        {
            unusable = true;
            out.reasons.push_back("el punto de referencia '" + name + "' no tiene posición (unknown)");
        }
        else
        {
            const ReferencePoint& pt = it->second;
            status = pt.status;
            origin = ReferenceOrigin::Json;
            // Con equals (receiver_axis) vale el centro del sensor, que ya está en `sensor`.
            if (!pt.equals_sensor_center)
                sensor = {*pt.x_px, *pt.y_px};
            // La medida de la sesión manda sobre el valor de partida del JSON (§7).
            // SUPUESTO: solo sustituye a un punto field_stop que el JSON ya declara y que es usable.
            if (name == "field_stop" && options.session_field_stop)
            {
                sensor = {options.session_field_stop->x_px, options.session_field_stop->y_px};
                status = ParamStatus::Measured;
                origin = ReferenceOrigin::Session;
            }
            // receiver_axis es el centro del C-SPAD: el eje supuesto más el offset (§4.4, D17). El estado sigue siendo
            // el del punto (assumed): el offset es un valor configurado, no una medida.
            if (name == "receiver_axis")
            {
                bool session = false;
                if (!apply_cspad_offset(out, cal, options, sensor, session))
                    unusable = true;
                else if (session)
                    origin = ReferenceOrigin::Session;   // SUPUESTO: el offset de la sesión marca el origen como sesión
            }
        }
    }

    if (unusable || !std::isfinite(sensor.x) || !std::isfinite(sensor.y))
    {
        if (!unusable)
        {
            unusable = true;
            out.reasons.push_back("la posición de '" + name + "' no es finita");
        }
        out.reference_requested = name;
        set_frame_center(out, s);
        return;
    }

    if (!crop_ok)
    {
        // Sin un recorte que quepa en el sensor no hay forma de llevar el punto al fotograma.
        out.reference_requested = name;
        out.warnings.push_back("el recorte no cabe en el sensor: '" + name + "' no se puede llevar al fotograma, "
                               "se usa frame_center");
        set_frame_center(out, s);
        return;
    }

    // sensor -> fotograma (recorte, §5.1), después reducción (§6).
    const FramePoint frame{sensor.x - static_cast<double>(s.roi_start_x), sensor.y - static_cast<double>(s.roi_start_y)};
    if (outside_frame(frame, s))
        out.warnings.push_back("el punto de referencia '" + name + "' cae fuera del fotograma, en (" +
                               std::to_string(frame.x) + "; " + std::to_string(frame.y) + ")");
    set_reference_full(out, name, frame, status, origin);
}

}   // namespace

// ---------------------------------------------------------------------------------------------------------------------
// ENLACE

BoundCalibration bind(const CalibrationSet& set, const frame_source::SeriesInfo& series,
                      const BindOptions& options) noexcept
{
    BoundCalibration out;
    try
    {
        out.camera_id = series.camera_id;

        // §13: reduction_k <= 0 es un error de configuración. Se sigue con k = 1 para dar una referencia en píxeles.
        if (options.reduction_k < 1)
        {
            out.state = CalibrationState::InvalidOptions;
            out.reasons.push_back("reduction_k debe ser >= 1 (es " + std::to_string(options.reduction_k) + ")");
            out.reduction_k = 1;
        }
        else
        {
            out.reduction_k = options.reduction_k;
        }

        const CameraCalibration* cal = set.find(series.camera_id);
        if (cal == nullptr)
        {
            // Nunca la calibración de otra cámara ni un CameraModel por defecto (§12, D1).
            if (out.state != CalibrationState::InvalidOptions)
                out.state = CalibrationState::Missing;
            out.reasons.push_back("el camera_id '" + series.camera_id + "' no tiene calibración: solo píxeles");
            if (!(options.manual_reference && set_manual(out, options)))
            {
                if (options.manual_reference)
                    out.warnings.push_back("el punto manual no es finito: se usa frame_center");
                else if (!options.reference.empty() && options.reference != kFrameCenter)
                    out.warnings.push_back("sin calibración no se puede resolver '" + options.reference +
                                           "': se usa frame_center");
                set_frame_center(out, series);
            }
            return out;
        }

        // Provisional salvo que la calibración diga expresamente que es final: sin validity también lo es.
        out.provisional = cal->validity.status != "final";

        // Comprobaciones de §12. Cada una añade un motivo; ninguna detiene a las demás.
        std::vector<std::string> mismatch;
        const bool crop_ok = crop_fits(series, *cal);
        if (!crop_ok)
            mismatch.push_back("el fotograma de " + std::to_string(series.width) + "x" + std::to_string(series.height) +
                               " con origen (" + std::to_string(series.roi_start_x) + ", " +
                               std::to_string(series.roi_start_y) + ") no cabe en el sensor de " +
                               std::to_string(cal->sensor_width_px) + "x" + std::to_string(cal->sensor_height_px));
        const bool cropped = series.roi_start_x != 0 || series.roi_start_y != 0 ||
                             series.width != cal->sensor_width_px || series.height != cal->sensor_height_px;
        if (crop_ok && cropped && series.acquisition_flip != frame_source::FlipMode::None)
            mismatch.push_back("recorte con volteo de adquisición distinto de none: no se sabe en qué coordenadas "
                               "están StartX/StartY (§5.2)");
        if (series.acquisition_flip != cal->acquisition_flip)
            mismatch.push_back("el volteo de la serie no es el que espera la calibración (§5.3)");
        if (series.bin != 1)
            mismatch.push_back("bin distinto de 1 (" + std::to_string(series.bin) + "): la calibración es para bin 1");
        const bool series_mono = series.sensor_pattern == frame_source::PixelFormat::Mono;
        const bool cal_mono = cal->sensor_pattern == frame_source::PixelFormat::Mono;
        if (series_mono != cal_mono)
            mismatch.push_back(series_mono ? "imagen monocroma con una calibración de cámara en color"
                                           : "imagen en color con una calibración de cámara monocroma");

        bool unusable = false;
        resolve_reference(out, *cal, series, options, crop_ok, unusable);

        for (const auto& m : mismatch)
            out.reasons.push_back(m);

        // Estado. Una referencia no usable o unas opciones imposibles no se aceptan con accept_mismatch.
        if (out.state == CalibrationState::InvalidOptions)
            return out;
        if (unusable)
            out.state = CalibrationState::ReferenceUnusable;
        else if (!mismatch.empty())
            out.state = options.accept_mismatch ? CalibrationState::MismatchAccepted : CalibrationState::Mismatch;
        else
            out.state = CalibrationState::Ready;

        if (out.state == CalibrationState::Ready || out.state == CalibrationState::MismatchAccepted)
        {
            // Los campos se rellenan por nombre (no por posición). El eje va en la referencia; a frameToMount se le
            // pasa (centroide − referencia).
            dpot::pointing::CameraModel m;
            m.arcsecPerPixel = cal->arcsec_per_px.value * static_cast<double>(out.reduction_k);
            m.rollDeg = cal->roll_deg.value;
            m.mirrored = cal->mirrored;
            m.axisX = out.ref_x_px;
            m.axisY = out.ref_y_px;
            out.model = m;
        }
        return out;
    }
    catch (...)
    {
        // Barrera (D12): ante un fallo interno no se publica ningún arcsec.
        BoundCalibration failed;
        failed.state = CalibrationState::Missing;
        failed.reasons.emplace_back("error interno al enlazar la calibración");
        return failed;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// CONVERSIÓN

namespace
{

/// Conversión de un desplazamiento (dx, dy) en píxeles del fotograma a cielo (§2.2, §8). Es el núcleo común de to_sky
/// (centroide − referencia) y de deviation_between (from − to).
SkyOffset sky_from_delta(const BoundCalibration& bound, double dx, double dy, const std::optional<Elevation>& elevation,
                         const BindOptions& options)
{
    SkyOffset sky;
    if (!std::isfinite(dx) || !std::isfinite(dy))
    {
        sky.daz_reason = DazReason::InvalidInput;
        return sky;
    }
    if (!bound.model)
    {
        sky.daz_reason = DazReason::CalibrationWithheld;
        return sky;
    }

    // §2.2: la rotación la hace frameToMount de dpot.
    const dpot::pointing::MountOffset m = dpot::pointing::frameToMount(*bound.model, dx, dy);
    if (!std::isfinite(m.dAzCosEl) || !std::isfinite(m.dEl))
    {
        sky.daz_reason = DazReason::InvalidInput;
        return sky;
    }
    sky.dAzCosEl_arcsec = m.dAzCosEl;
    sky.dEl_arcsec = m.dEl;

    // dAz = dAzCosEl / cos(El), solo con una elevación válida y por debajo del umbral (§8.2, §8.3, §13).
    if (!elevation || !std::isfinite(elevation->rad) || elevation->rad < 0.0 || elevation->rad > kPi / 2.0 + kAngleEps)
    {
        sky.daz_reason = DazReason::ElevationUnavailable;
        return sky;
    }
    // SUPUESTO: un umbral no finito se sustituye por el valor por defecto.
    const double max_deg = std::isfinite(options.max_elevation_for_daz_deg) ? options.max_elevation_for_daz_deg
                                                                             : kDefaultMaxElevationDeg;
    const double cos_el = std::cos(elevation->rad);
    if (elevation->rad > max_deg * kPi / 180.0 + kAngleEps || cos_el < kMinCosEl)
    {
        sky.daz_reason = DazReason::NearZenith;
        return sky;
    }
    const double daz = m.dAzCosEl / cos_el;
    if (!std::isfinite(daz))
    {
        sky.daz_reason = DazReason::NearZenith;
        return sky;
    }
    sky.dAz_arcsec = daz;
    sky.daz_reason = DazReason::None;
    sky.elevation_source = elevation->source;
    return sky;
}

}   // namespace

SkyOffset to_sky(const BoundCalibration& bound, double x, double y, const std::optional<Elevation>& elevation,
                 const BindOptions& options) noexcept
{
    try
    {
        return sky_from_delta(bound, x - bound.ref_x_px, y - bound.ref_y_px, elevation, options);
    }
    catch (...)
    {
        return SkyOffset{std::nullopt, std::nullopt, std::nullopt, DazReason::InvalidInput, std::nullopt};
    }
}

Deviation to_deviation(const BoundCalibration& bound, double x, double y, const std::optional<Elevation>& elevation,
                       const BindOptions& options) noexcept
{
    Deviation dev;
    try
    {
        dev.dx_px = x - bound.ref_x_px;
        dev.dy_px = y - bound.ref_y_px;
        dev.reference_used = bound.reference_name;
        dev.reference_requested = bound.reference_requested;
        // Sin modelo (Missing, Mismatch...) solo hay píxeles; con un centroide no finito tampoco hay cielo.
        if (bound.model && std::isfinite(x) && std::isfinite(y))
            dev.sky = to_sky(bound, x, y, elevation, options);
    }
    catch (...)
    {
        dev.sky.reset();
    }
    return dev;
}

Deviation deviation_between(const BoundCalibration& bound, double x_from, double y_from, double x_to, double y_to,
                            const std::optional<Elevation>& elevation, const BindOptions& options,
                            std::string reference_used) noexcept
{
    Deviation dev;
    try
    {
        dev.dx_px = x_from - x_to;
        dev.dy_px = y_from - y_to;
        dev.reference_used = std::move(reference_used);
        // Misma regla que to_deviation: sin modelo o con un valor no finito, solo píxeles.
        if (bound.model && std::isfinite(x_from) && std::isfinite(y_from) && std::isfinite(x_to) &&
            std::isfinite(y_to))
            dev.sky = sky_from_delta(bound, dev.dx_px, dev.dy_px, elevation, options);
    }
    catch (...)
    {
        dev.sky.reset();
    }
    return dev;
}

std::optional<std::pair<double, double>> sky_to_px(const BoundCalibration& bound, double dAzCosEl_arcsec,
                                                   double dEl_arcsec) noexcept
{
    try
    {
        if (!bound.model)
            return std::nullopt;
        return invert_model(*bound.model, dAzCosEl_arcsec, dEl_arcsec);
    }
    catch (...)
    {
        return std::nullopt;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// INCERTIDUMBRE (§9)

CalibrationBound calibration_bound(const CameraCalibration& calibration, double offset_arcsec) noexcept
{
    CalibrationBound out;
    try
    {
        const Param& scale = calibration.arcsec_per_px;
        const Param& roll = calibration.roll_deg;
        out.complete = scale.sigma.has_value() && roll.sigma.has_value();
        // SUPUESTO: «usadas» son las sigma presentes; con alguna ausente la cota es incompleta y nunca estadística.
        out.statistical = out.complete && scale.sigma_kind == SigmaKind::Dispersion1Sigma &&
                          roll.sigma_kind == SigmaKind::Dispersion1Sigma;
        if (!std::isfinite(offset_arcsec) || !(scale.value > 0.0))
        {
            out.sigma_arcsec = std::numeric_limits<double>::quiet_NaN();
            out.complete = false;
            out.statistical = false;
            return out;
        }
        const double d = std::fabs(offset_arcsec);
        // §9.1: el giro rota el vector (error perpendicular, sigma_r en radianes) y la escala lo estira.
        const double sigma_giro = roll.sigma ? d * (*roll.sigma) * kPi / 180.0 : 0.0;
        const double sigma_escala = scale.sigma ? d * (*scale.sigma) / scale.value : 0.0;
        out.sigma_arcsec = std::sqrt(sigma_giro * sigma_giro + sigma_escala * sigma_escala);
        return out;
    }
    catch (...)
    {
        return CalibrationBound{};
    }
}

}   // namespace degoras::calibration
