// Carga y validación del JSON de calibraciones (docs/diseno/calibracion.md §10).
//
// Reglas de este fichero:
//  - Nada lanza hacia fuera. El JSON se lee con parse(..., allow_exceptions = false) y se comprueba el tipo de
//    cada valor antes de leerlo (nunca .at() ni get<>() a ciegas). Encima hay una barrera try/catch (arquitectura D12).
//  - Se informa de TODOS los problemas, cada uno con la ruta del campo. Una cámara con algún error no se carga.

// C++ INCLUDES
#include <cmath>        // std::isfinite, std::floor
#include <cstddef>      // std::size_t
#include <fstream>      // std::ifstream
#include <initializer_list>  // std::initializer_list
#include <iterator>     // std::istreambuf_iterator
#include <optional>     // std::optional
#include <set>          // std::set
#include <string>       // std::string
#include <string_view>  // std::string_view
#include <utility>      // std::move
#include <vector>       // std::vector

// THIRD PARTY INCLUDES
#include <nlohmann/json.hpp>

// PROJECT INCLUDES
#include "degoras/calibration/calibration.hpp"

namespace degoras::calibration
{
namespace
{

using json = nlohmann::json;

/// Única versión mayor del formato que se acepta (§10.1).
constexpr int kSchemaVersion = 1;

/// Por encima de este giro (en valor absoluto) se avisa: los dos giros reales son de ~1° (§10.2).
constexpr double kRollWarnDeg = 10.0;

/// Tope razonable del tamaño del sensor: evita desbordar el int con un JSON absurdo.
constexpr double kMaxSensorPx = 1.0e6;

constexpr const char* kSensorCenter = "sensor_center";
constexpr const char* kFrameCenter = "frame_center";

// ---------------------------------------------------------------------------------------------------------------------
// UTILIDADES

/// Recoge los errores y avisos de la carga.
struct Sink
{
    std::vector<Issue>& errors;
    std::vector<Issue>& warnings;

    void error(std::string where, std::string message) { errors.push_back({std::move(where), std::move(message)}); }
    void warn(std::string where, std::string message) { warnings.push_back({std::move(where), std::move(message)}); }
};

std::string join(const std::string& base, std::string_view key)
{
    return base.empty() ? std::string(key) : base + "." + std::string(key);
}

/// El miembro `key` de un objeto, o nullptr si no está (o si `obj` no es un objeto).
const json* member(const json& obj, std::string_view key)
{
    const auto it = obj.find(std::string(key));
    return it == obj.end() ? nullptr : &*it;
}

bool is_null_or_absent(const json* v) { return v == nullptr || v->is_null(); }

/// Avisa de cada clave de `obj` que no está en `known` (caza erratas: no se ignoran en silencio).
void warn_unknown_keys(const json& obj, const std::string& path, std::initializer_list<std::string_view> known,
                       Sink& sink)
{
    for (const auto& item : obj.items())
    {
        bool found = false;
        for (const auto& k : known)
            found = found || (k == item.key());
        if (!found)
            sink.warn(join(path, item.key()), "clave desconocida; se ignora");
    }
}

/// Fecha AAAA-MM-DD que existe en el calendario.
bool valid_date(const std::string& s)
{
    if (s.size() != 10 || s[4] != '-' || s[7] != '-')
        return false;
    for (std::size_t i = 0; i < s.size(); ++i)
        if (i != 4 && i != 7 && (s[i] < '0' || s[i] > '9'))
            return false;
    const int year = std::stoi(s.substr(0, 4));
    const int month = std::stoi(s.substr(5, 2));
    const int day = std::stoi(s.substr(8, 2));
    if (year < 1 || month < 1 || month > 12 || day < 1)
        return false;
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return day <= days[month - 1] + ((month == 2 && leap) ? 1 : 0);
}

/// Lee un número finito de `obj[key]`. Si falta: error si `required`. Si no es número o no es finito: error.
std::optional<double> number_field(const json& obj, std::string_view key, const std::string& path, bool required,
                                   Sink& sink)
{
    const json* v = member(obj, key);
    const std::string where = join(path, key);
    if (v == nullptr)
    {
        if (required)
            sink.error(where, "falta el campo");
        return std::nullopt;
    }
    if (!v->is_number())
    {
        sink.error(where, "debe ser un número");
        return std::nullopt;
    }
    const double x = v->get<double>();
    if (!std::isfinite(x))
    {
        sink.error(where, "el número no es finito");
        return std::nullopt;
    }
    return x;
}

/// Lee una cadena de `obj[key]`; con `non_empty` exige que no sea vacía.
std::optional<std::string> string_field(const json& obj, std::string_view key, const std::string& path, bool required,
                                        bool non_empty, Sink& sink)
{
    const json* v = member(obj, key);
    const std::string where = join(path, key);
    if (v == nullptr)
    {
        if (required)
            sink.error(where, "falta el campo");
        return std::nullopt;
    }
    if (!v->is_string())
    {
        sink.error(where, "debe ser una cadena de texto");
        return std::nullopt;
    }
    std::string s = v->get<std::string>();
    if (non_empty && s.empty())
    {
        sink.error(where, "no puede estar vacío");
        return std::nullopt;
    }
    return s;
}

/// Entero positivo del sensor.
std::optional<int> sensor_size(const json& obj, std::string_view key, const std::string& path, Sink& sink)
{
    const auto v = number_field(obj, key, path, true, sink);
    if (!v)
        return std::nullopt;
    const std::string where = join(path, key);
    if (std::floor(*v) != *v)
    {
        sink.error(where, "debe ser un entero");
        return std::nullopt;
    }
    if (*v <= 0.0)
    {
        sink.error(where, "debe ser mayor que 0");
        return std::nullopt;
    }
    if (*v > kMaxSensorPx)
    {
        sink.error(where, "valor demasiado grande");
        return std::nullopt;
    }
    return static_cast<int>(*v);
}

/// `status` de un valor: obligatorio y de la lista cerrada.
std::optional<ParamStatus> read_status(const json& obj, const std::string& path, Sink& sink)
{
    const auto s = string_field(obj, "status", path, true, false, sink);
    if (!s)
        return std::nullopt;
    if (*s == "confirmed") return ParamStatus::Confirmed;
    if (*s == "measured") return ParamStatus::Measured;
    if (*s == "assumed") return ParamStatus::Assumed;
    if (*s == "pending") return ParamStatus::Pending;
    if (*s == "unknown") return ParamStatus::Unknown;
    sink.error(join(path, "status"), "valor no válido: '" + *s + "' (confirmed, measured, assumed, pending o unknown)");
    return std::nullopt;
}

/// `measured_on`: ausente o null = fecha desconocida (aviso solo con measured o confirmed); si está, AAAA-MM-DD.
std::optional<std::string> read_measured_on(const json& obj, const std::string& path,
                                            std::optional<ParamStatus> status, Sink& sink)
{
    const json* v = member(obj, "measured_on");
    const std::string where = join(path, "measured_on");
    if (is_null_or_absent(v))
    {
        if (status && (*status == ParamStatus::Measured || *status == ParamStatus::Confirmed))
            sink.warn(where, "sin fecha de medida");
        return std::nullopt;
    }
    if (!v->is_string() || !valid_date(v->get<std::string>()))
    {
        sink.error(where, "fecha mal formada (se espera AAAA-MM-DD)");
        return std::nullopt;
    }
    return v->get<std::string>();
}

// ---------------------------------------------------------------------------------------------------------------------
// BLOQUES DE UNA CÁMARA

/// Escala o giro: {value, sigma, sigma_kind, status, measured_on, source}. Sin valor (unknown) no hay calibración.
std::optional<Param> read_param(const json& cam, std::string_view key, const std::string& cam_path, Sink& sink)
{
    const std::string path = join(cam_path, key);
    const json* obj = member(cam, key);
    if (obj == nullptr)
    {
        sink.error(path, "falta el parámetro obligatorio (no hay valores por defecto)");
        return std::nullopt;
    }
    if (!obj->is_object())
    {
        sink.error(path, "debe ser un objeto");
        return std::nullopt;
    }
    const std::size_t errors_before = sink.errors.size();
    warn_unknown_keys(*obj, path, {"value", "sigma", "sigma_kind", "status", "measured_on", "source"}, sink);

    Param p;
    if (const auto v = number_field(*obj, "value", path, true, sink))
        p.value = *v;

    // sigma: ausente o null = desconocida (permitido); si está, número finito >= 0.
    const json* sigma = member(*obj, "sigma");
    if (!is_null_or_absent(sigma))
    {
        if (!sigma->is_number() || !std::isfinite(sigma->get<double>()))
            sink.error(join(path, "sigma"), "debe ser un número finito o null");
        else if (sigma->get<double>() < 0.0)
            sink.error(join(path, "sigma"), "no puede ser negativa");
        else
            p.sigma = sigma->get<double>();
    }

    // sigma_kind va con sigma: obligatorio si hay sigma y prohibido si no la hay.
    const json* kind = member(*obj, "sigma_kind");
    const std::string kind_where = join(path, "sigma_kind");
    if (!is_null_or_absent(sigma))
    {
        if (is_null_or_absent(kind))
            sink.error(kind_where, "falta: toda sigma lleva su sigma_kind (budget o dispersion_1sigma)");
    }
    else if (!is_null_or_absent(kind))
    {
        sink.error(kind_where, "sigma_kind con sigma desconocida (null)");
    }
    if (!is_null_or_absent(kind))
    {
        if (!kind->is_string())
            sink.error(kind_where, "debe ser una cadena de texto");
        else if (kind->get<std::string>() == "budget")
            p.sigma_kind = SigmaKind::Budget;
        else if (kind->get<std::string>() == "dispersion_1sigma")
            p.sigma_kind = SigmaKind::Dispersion1Sigma;
        else
            sink.error(kind_where, "valor no válido: '" + kind->get<std::string>() + "' (budget o dispersion_1sigma)");
    }

    const auto status = read_status(*obj, path, sink);
    if (status)
    {
        p.status = *status;
        if (*status == ParamStatus::Unknown)
            sink.error(join(path, "status"), "un parámetro físico 'unknown' no tiene valor: sin él no hay calibración");
    }
    p.measured_on = read_measured_on(*obj, path, status, sink);
    if (const auto s = string_field(*obj, "source", path, true, true, sink))
        p.source = *s;

    if (sink.errors.size() != errors_before)
        return std::nullopt;
    return p;
}

/// Bloque sensor: tamaño, píxel (informativo) y patrón de color.
void read_sensor(const json& cam, const std::string& cam_path, CameraCalibration& out, Sink& sink)
{
    const std::string path = join(cam_path, "sensor");
    const json* obj = member(cam, "sensor");
    if (obj == nullptr)
    {
        sink.error(path, "falta el bloque obligatorio");
        return;
    }
    if (!obj->is_object())
    {
        sink.error(path, "debe ser un objeto");
        return;
    }
    warn_unknown_keys(*obj, path, {"width_px", "height_px", "pixel_um", "pattern"}, sink);
    if (const auto w = sensor_size(*obj, "width_px", path, sink))
        out.sensor_width_px = *w;
    if (const auto h = sensor_size(*obj, "height_px", path, sink))
        out.sensor_height_px = *h;

    // pixel_um es solo informativo: si está mal, se avisa y se ignora.
    if (const json* px = member(*obj, "pixel_um"); !is_null_or_absent(px))
    {
        if (px->is_number() && std::isfinite(px->get<double>()) && px->get<double>() > 0.0)
            out.pixel_um = px->get<double>();
        else
            sink.warn(join(path, "pixel_um"), "debe ser un número positivo; se ignora");
    }

    // pattern: {value, status, source}. Hace falta para la comprobación color / monocromo de calibracion.md §12.
    const std::string pattern_path = join(path, "pattern");
    const json* pat = member(*obj, "pattern");
    if (pat == nullptr)
    {
        sink.error(pattern_path, "falta el patrón de color del sensor");
        return;
    }
    if (!pat->is_object())
    {
        sink.error(pattern_path, "debe ser un objeto");
        return;
    }
    warn_unknown_keys(*pat, pattern_path, {"value", "status", "source"}, sink);
    if (const auto v = string_field(*pat, "value", pattern_path, true, false, sink))
    {
        if (*v == "none") out.sensor_pattern = frame_source::PixelFormat::Mono;
        else if (*v == "RGGB") out.sensor_pattern = frame_source::PixelFormat::BayerRGGB;
        else if (*v == "GRBG") out.sensor_pattern = frame_source::PixelFormat::BayerGRBG;
        else if (*v == "GBRG") out.sensor_pattern = frame_source::PixelFormat::BayerGBRG;
        else if (*v == "BGGR") out.sensor_pattern = frame_source::PixelFormat::BayerBGGR;
        else
            sink.error(join(pattern_path, "value"), "valor no válido: '" + *v + "' (none, RGGB, GRBG, GBRG o BGGR)");
    }
    if (const auto st = read_status(*pat, pattern_path, sink))
        out.pattern_status = *st;
    string_field(*pat, "source", pattern_path, true, true, sink);
}

/// acquisition_flip: none, horizontal, vertical o both.
void read_flip(const json& cam, const std::string& cam_path, CameraCalibration& out, Sink& sink)
{
    const auto v = string_field(cam, "acquisition_flip", cam_path, true, false, sink);
    if (!v)
        return;
    if (*v == "none") out.acquisition_flip = frame_source::FlipMode::None;
    else if (*v == "horizontal") out.acquisition_flip = frame_source::FlipMode::Horizontal;
    else if (*v == "vertical") out.acquisition_flip = frame_source::FlipMode::Vertical;
    else if (*v == "both") out.acquisition_flip = frame_source::FlipMode::Both;
    else
        sink.error(join(cam_path, "acquisition_flip"),
                   "valor no válido: '" + *v + "' (none, horizontal, vertical o both)");
}

void read_validity(const json& cam, const std::string& cam_path, CameraCalibration& out, Sink& sink)
{
    const std::string path = join(cam_path, "validity");
    const json* obj = member(cam, "validity");
    if (obj == nullptr)
    {
        sink.warn(path, "falta 'validity': no se sabe si los valores son provisionales");
        return;
    }
    if (!obj->is_object())
    {
        sink.error(path, "debe ser un objeto");
        return;
    }
    warn_unknown_keys(*obj, path, {"status", "note"}, sink);
    if (const auto s = string_field(*obj, "status", path, true, false, sink))
    {
        if (*s == "provisional" || *s == "final")
            out.validity.status = *s;
        else
            sink.error(join(path, "status"), "valor no válido: '" + *s + "' (provisional o final)");
    }
    if (const auto n = string_field(*obj, "note", path, false, false, sink))
        out.validity.note = *n;
}

/// Un punto de referencia (§4, §10.1, §10.2).
std::optional<ReferencePoint> read_reference_point(const json& obj, const std::string& path, const CameraCalibration& cam,
                                                   Sink& sink)
{
    if (!obj.is_object())
    {
        sink.error(path, "debe ser un objeto");
        return std::nullopt;
    }
    const std::size_t errors_before = sink.errors.size();
    warn_unknown_keys(obj, path, {"x_px", "y_px", "radius_px", "equals", "status", "measured_on", "source"}, sink);

    ReferencePoint pt;
    const auto status = read_status(obj, path, sink);
    if (status)
        pt.status = *status;
    pt.measured_on = read_measured_on(obj, path, status, sink);
    if (const auto s = string_field(obj, "source", path, true, true, sink))
        pt.source = *s;

    const bool has_xy = member(obj, "x_px") != nullptr || member(obj, "y_px") != nullptr;
    const bool has_equals = member(obj, "equals") != nullptr;

    if (status && *status == ParamStatus::Unknown)
    {
        // Sin valor: no puede traer posición.
        if (has_xy || has_equals)
            sink.error(path, "un punto 'unknown' no puede llevar coordenadas ni equals");
    }
    else if (has_xy && has_equals)
    {
        sink.error(path, "lleva coordenadas y equals a la vez: solo una de las dos");
    }
    else if (!has_xy && !has_equals)
    {
        if (status)
            sink.error(path, "falta la posición: coordenadas (x_px, y_px) o equals");
    }
    else if (has_equals)
    {
        const auto eq = string_field(obj, "equals", path, true, false, sink);
        if (eq && *eq != kSensorCenter)
            sink.error(join(path, "equals"), "solo se admite \"" + std::string(kSensorCenter) + "\"");
        else if (eq)
            pt.equals_sensor_center = true;
    }
    else
    {
        pt.x_px = number_field(obj, "x_px", path, true, sink);
        pt.y_px = number_field(obj, "y_px", path, true, sink);
        // Fuera del sensor: se carga, pero se avisa (calibracion.md §10.2). El origen es el centro del píxel (§4,
        // sensor_center = ((W-1)/2, (H-1)/2)), así que el borde del sensor está en -0,5 y en W-0,5 (H-0,5).
        if (pt.x_px && pt.y_px && cam.sensor_width_px > 0 && cam.sensor_height_px > 0 &&
            (*pt.x_px < -0.5 || *pt.x_px > cam.sensor_width_px - 0.5 || *pt.y_px < -0.5 ||
             *pt.y_px > cam.sensor_height_px - 0.5))
            sink.warn(path, "el punto cae fuera del sensor");
    }

    // radius_px es opcional; si está, positivo y finito.
    if (const json* r = member(obj, "radius_px"); !is_null_or_absent(r))
    {
        const auto radius = number_field(obj, "radius_px", path, false, sink);
        if (radius && *radius <= 0.0)
            sink.error(join(path, "radius_px"), "debe ser mayor que 0");
        else
            pt.radius_px = radius;
    }

    if (sink.errors.size() != errors_before)
        return std::nullopt;
    return pt;
}

void read_reference_points(const json& cam, const std::string& cam_path, CameraCalibration& out, Sink& sink)
{
    const std::string path = join(cam_path, "reference_points");
    const json* obj = member(cam, "reference_points");
    if (obj == nullptr)
        return;   // sin puntos propios: solo existe sensor_center
    if (!obj->is_object())
    {
        sink.error(path, "debe ser un objeto");
        return;
    }
    for (const auto& item : obj->items())
    {
        const std::string name = item.key();
        const std::string point_path = join(path, name);
        // sensor_center y frame_center se derivan: el JSON no puede definirlos (§4.2).
        if (name == kSensorCenter || name == kFrameCenter)
        {
            sink.error(point_path, "nombre reservado: se deriva, no se define en el JSON");
            continue;
        }
        if (auto pt = read_reference_point(item.value(), point_path, out, sink))
            out.reference_points.emplace(name, std::move(*pt));
    }
}

/// default_reference: sensor_center o el nombre de un punto del JSON.
void read_default_reference(const json& cam, const std::string& cam_path, CameraCalibration& out, Sink& sink)
{
    const json* v = member(cam, "default_reference");
    const std::string where = join(cam_path, "default_reference");
    if (v == nullptr)
    {
        // SUPUESTO: calibracion.md §4.1 fija sensor_center como referencia por defecto.
        sink.warn(where, "falta; se usa 'sensor_center'");
        out.default_reference = kSensorCenter;
        return;
    }
    if (!v->is_string())
    {
        sink.error(where, "debe ser una cadena de texto");
        return;
    }
    const std::string name = v->get<std::string>();
    const json* points = member(cam, "reference_points");
    const bool exists = name == kSensorCenter || (points != nullptr && member(*points, name) != nullptr);
    if (!exists)
    {
        sink.error(where, "no existe el punto '" + name + "' (sensor_center o uno de reference_points)");
        return;
    }
    out.default_reference = name;
    // Un punto 'unknown' existe pero no tiene posición: no se puede medir respecto a él.
    if (const auto it = out.reference_points.find(name); it != out.reference_points.end() && !it->second.usable())
        sink.warn(where, "la referencia por defecto no tiene posición");
}

/// Bloque cspad (§4.4). Solo tiene sentido en la cámara con receiver_axis; en otra se avisa y se ignora.
void read_cspad(const json& cam, const std::string& cam_path, CameraCalibration& out, Sink& sink)
{
    const json* obj = member(cam, "cspad");
    if (obj == nullptr)
        return;
    const std::string path = join(cam_path, "cspad");
    if (out.reference_points.find("receiver_axis") == out.reference_points.end())
    {
        sink.warn(path, "cspad en una cámara sin receiver_axis; se ignora");
        return;
    }
    if (!obj->is_object())
    {
        sink.error(path, "debe ser un objeto");
        return;
    }
    warn_unknown_keys(*obj, path, {"field_arcsec", "offset_arcsec"}, sink);

    CSpad c;

    // field_arcsec: {value: [ancho, alto], status, source}; cada valor finito y > 0.
    const std::string field_path = join(path, "field_arcsec");
    if (const json* f = member(*obj, "field_arcsec"); f == nullptr)
    {
        // SUPUESTO: el campo es lo que justifica el bloque, así que se exige.
        sink.error(field_path, "falta el campo del C-SPAD");
    }
    else if (!f->is_object())
    {
        sink.error(field_path, "debe ser un objeto");
    }
    else
    {
        warn_unknown_keys(*f, field_path, {"value", "sigma", "status", "measured_on", "source"}, sink);
        // sigma: ausente o null = desconocida; si está, número finito >= 0.
        if (const json* sigma = member(*f, "sigma"); !is_null_or_absent(sigma))
        {
            if (!sigma->is_number() || !std::isfinite(sigma->get<double>()) || sigma->get<double>() < 0.0)
                sink.error(join(field_path, "sigma"), "debe ser un número finito mayor o igual que 0, o null");
            else
                c.field_sigma_arcsec = sigma->get<double>();
        }
        const json* value = member(*f, "value");
        if (value == nullptr || !value->is_array() || value->size() != 2)
        {
            sink.error(join(field_path, "value"), "debe ser una lista de dos números [ancho, alto]");
        }
        else
        {
            for (std::size_t i = 0; i < 2; ++i)
            {
                const json& e = (*value)[i];
                if (!e.is_number() || !std::isfinite(e.get<double>()) || e.get<double>() <= 0.0)
                {
                    sink.error(join(field_path, "value"), "los dos valores deben ser números finitos mayores que 0");
                    break;
                }
                c.field_arcsec[i] = e.get<double>();
            }
        }
        const auto field_status = read_status(*f, field_path, sink);
        if (field_status)
            c.status = *field_status;
        c.measured_on = read_measured_on(*f, field_path, field_status, sink);
        if (const auto s = string_field(*f, "source", field_path, true, true, sink))
            c.source = *s;
    }

    // offset_arcsec: {daz_cos_el, del, status, source}; finitos. Si falta el bloque, (0, 0) por defecto.
    const std::string offset_path = join(path, "offset_arcsec");
    if (const json* o = member(*obj, "offset_arcsec"); o != nullptr)
    {
        if (!o->is_object())
        {
            sink.error(offset_path, "debe ser un objeto");
        }
        else
        {
            warn_unknown_keys(*o, offset_path, {"daz_cos_el", "del", "status", "measured_on", "source"}, sink);
            if (const auto v = number_field(*o, "daz_cos_el", offset_path, true, sink))
                c.offset_daz_cos_el_arcsec = *v;
            if (const auto v = number_field(*o, "del", offset_path, true, sink))
                c.offset_del_arcsec = *v;
            const auto st = read_status(*o, offset_path, sink);
            if (st)
                c.offset_status = *st;
            c.offset_measured_on = read_measured_on(*o, offset_path, st, sink);
            if (const auto s = string_field(*o, "source", offset_path, true, true, sink))
                c.offset_source = *s;
        }
    }
    else
    {
        c.offset_source = "por defecto: centrado (ROA, 16/12/2026)";
    }
    out.cspad = std::move(c);
}

/// Una entrada de "cameras". Devuelve la calibración solo si no ha dado ningún error.
std::optional<CameraCalibration> read_camera(const std::string& id, const json& j, Sink& sink)
{
    if (!j.is_object())
    {
        sink.error(id, "la cámara debe ser un objeto");
        return std::nullopt;
    }
    const std::size_t errors_before = sink.errors.size();
    warn_unknown_keys(j, id,
                      {"description", "sensor", "acquisition_flip", "mirrored", "arcsec_per_px", "roll_deg",
                       "validity", "default_reference", "reference_points", "cspad"},
                      sink);

    CameraCalibration cam;
    cam.camera_id = id;
    if (const auto d = string_field(j, "description", id, false, false, sink))
        cam.description = *d;
    read_sensor(j, id, cam, sink);
    read_flip(j, id, cam, sink);

    if (const json* m = member(j, "mirrored"); m == nullptr)
        sink.error(join(id, "mirrored"), "falta el parámetro obligatorio (no hay valores por defecto)");
    else if (!m->is_boolean())
        sink.error(join(id, "mirrored"), "debe ser true o false");
    else
        cam.mirrored = m->get<bool>();

    if (auto p = read_param(j, "arcsec_per_px", id, sink))
    {
        if (p->value <= 0.0)
            sink.error(join(join(id, "arcsec_per_px"), "value"), "la escala debe ser mayor que 0");
        cam.arcsec_per_px = std::move(*p);
    }
    if (auto p = read_param(j, "roll_deg", id, sink))
    {
        if (std::fabs(p->value) > kRollWarnDeg)
            sink.warn(join(join(id, "roll_deg"), "value"), "giro mayor de 10°; los dos giros reales son de ~1°");
        cam.roll_deg = std::move(*p);
    }

    read_validity(j, id, cam, sink);
    read_reference_points(j, id, cam, sink);
    read_default_reference(j, id, cam, sink);
    read_cspad(j, id, cam, sink);

    if (sink.errors.size() != errors_before)
        return std::nullopt;
    return cam;
}

// ---------------------------------------------------------------------------------------------------------------------
// DOCUMENTO

/// Detecta las claves repetidas dentro de un mismo objeto: nlohmann se queda con la última en silencio, así que se
/// vigilan durante el análisis. Sirve para el camera_id repetido (§10.2) y para avisar de cualquier otra repetición.
class DuplicateKeyFinder
{
public:
    /// (ruta del objeto que contiene la clave, clave repetida)
    std::vector<std::pair<std::string, std::string>> duplicates;

    bool on_event(json::parse_event_t event, const json& parsed)
    {
        switch (event)
        {
        case json::parse_event_t::object_start:
            stack_.push_back({true, {}, {}});
            break;
        case json::parse_event_t::array_start:
            stack_.push_back({false, {}, {}});
            break;
        case json::parse_event_t::object_end:
        case json::parse_event_t::array_end:
            if (!stack_.empty())
                stack_.pop_back();
            break;
        case json::parse_event_t::key:
            if (!stack_.empty() && parsed.is_string())
            {
                Frame& top = stack_.back();
                top.current = parsed.get<std::string>();
                if (!top.keys.insert(top.current).second)
                    duplicates.emplace_back(parent_path(), top.current);
            }
            break;
        default:
            break;
        }
        return true;   // nunca se descarta nada: el resultado es el mismo que sin vigilar
    }

private:
    struct Frame
    {
        bool is_object;
        std::set<std::string> keys;
        std::string current;
    };
    std::vector<Frame> stack_;

    /// Ruta del objeto abierto: las claves actuales de los objetos que lo contienen.
    std::string parent_path() const
    {
        std::string path;
        for (std::size_t i = 0; i + 1 < stack_.size(); ++i)
            if (stack_[i].is_object && !stack_[i].current.empty())
                path = join(path, stack_[i].current);
        return path;
    }
};

/// Analiza y valida el documento. Devuelve false si falla el fichero entero (no hay conjunto que devolver).
bool parse_document(std::string_view text, CalibrationSet::CameraMap& out, Sink& sink)
{
    // Un BOM de UTF-8 al principio (lo añaden algunos editores de Windows) no es parte del JSON.
    if (text.size() >= 3 && text.substr(0, 3) == "\xEF\xBB\xBF")
        text.remove_prefix(3);

    DuplicateKeyFinder finder;
    const json doc = json::parse(
        std::string(text),
        [&finder](int, json::parse_event_t event, json& parsed) { return finder.on_event(event, parsed); },
        false);
    if (doc.is_discarded())
    {
        sink.error("$", "JSON mal formado");
        return false;
    }
    if (!doc.is_object())
    {
        sink.error("$", "el documento debe ser un objeto JSON");
        return false;
    }

    warn_unknown_keys(doc, "", {"schema_version", "cameras"}, sink);

    // Versión del formato: la misma versión mayor. Con otra, el resto del fichero no se interpreta.
    const json* version = member(doc, "schema_version");
    if (version == nullptr)
    {
        sink.error("schema_version", "falta la versión del formato");
        return false;
    }
    if (!version->is_number() || version->get<double>() != std::floor(version->get<double>()))
    {
        sink.error("schema_version", "debe ser un entero");
        return false;
    }
    if (version->get<double>() != static_cast<double>(kSchemaVersion))
    {
        sink.error("schema_version", "versión no soportada (se admite la " + std::to_string(kSchemaVersion) + ")");
        return false;
    }

    const json* cameras = member(doc, "cameras");
    if (cameras == nullptr || !cameras->is_object())
    {
        sink.error("cameras", cameras == nullptr ? "falta el diccionario de cámaras" : "debe ser un objeto");
        return false;
    }

    std::set<std::string> repeated_ids;
    for (const auto& [path, key] : finder.duplicates)
    {
        if (path == "cameras")
            repeated_ids.insert(key);
        else
            sink.warn(join(path, key), "clave repetida; se usa el último valor");
    }

    if (cameras->empty())
        sink.warn("cameras", "no hay ninguna cámara");

    for (const auto& item : cameras->items())
    {
        const std::string id = item.key();
        if (id.empty())
        {
            sink.error("cameras", "camera_id vacío");
            continue;
        }
        if (repeated_ids.count(id) != 0)
        {
            // Con dos entradas no se sabe cuál vale: no se carga ninguna.
            sink.error(id, "camera_id repetido");
            continue;
        }
        if (auto cam = read_camera(id, item.value(), sink))
            out.emplace(id, std::move(*cam));
    }
    return true;
}

/// Mensaje de último recurso de la barrera: lo que no se pueda construir se omite, pero nunca se lanza.
void add_internal_error(LoadResult& result) noexcept
{
    try
    {
        result.errors.push_back({"$", "error interno al cargar la calibración"});
    }
    catch (...)
    {
    }
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// CalibrationSet

LoadResult CalibrationSet::load_text(std::string_view json_text) noexcept
{
    LoadResult result;
    try
    {
        Sink sink{result.errors, result.warnings};
        CalibrationSet set;
        if (parse_document(json_text, set.cameras_, sink))
            result.set = std::move(set);
    }
    catch (...)
    {
        // Barrera (arquitectura D12): ninguna excepción sale de la carga.
        result.set.reset();
        add_internal_error(result);
    }
    return result;
}

LoadResult CalibrationSet::load_file(const std::filesystem::path& path) noexcept
{
    try
    {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec))
        {
            LoadResult result;
            result.errors.push_back({path.generic_string(), "el fichero no existe o no es un fichero normal"});
            return result;
        }
        std::ifstream in(path, std::ios::binary);
        if (!in)
        {
            LoadResult result;
            result.errors.push_back({path.generic_string(), "no se puede abrir el fichero"});
            return result;
        }
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (in.bad())
        {
            LoadResult result;
            result.errors.push_back({path.generic_string(), "error al leer el fichero"});
            return result;
        }
        return load_text(text);
    }
    catch (...)
    {
        LoadResult result;
        add_internal_error(result);
        return result;
    }
}

const CameraCalibration* CalibrationSet::find(std::string_view camera_id) const noexcept
{
    const auto it = cameras_.find(camera_id);
    return it == cameras_.end() ? nullptr : &it->second;
}

} // namespace degoras::calibration
