#pragma once

// Calibración por cámara: tipos y carga del fichero JSON (docs/diseno/calibracion.md §10 y §11).
// Esta cabecera solo contiene lo necesario para cargar y consultar las calibraciones; el enlace con la
// serie (bind) y las conversiones píxel <-> cielo se añaden en cabeceras propias.

// C++ INCLUDES
#include <array>        // std::array: campo del C-SPAD
#include <cstddef>      // std::size_t
#include <filesystem>   // std::filesystem::path
#include <functional>   // std::less<>: búsqueda por string_view sin copiar
#include <map>          // std::map
#include <optional>     // std::optional: valores que pueden no existir
#include <string>       // std::string
#include <string_view>  // std::string_view
#include <vector>       // std::vector

// PROJECT INCLUDES
#include "frame_source/frame_source.hpp"   // frame_source::FlipMode y frame_source::PixelFormat

// NAMESPACES
namespace degoras::calibration
{

// ---------------------------------------------------------------------------------------------------------------------
// ENUMERACIONES

/// Estado de un valor del JSON (calibracion.md §3). Unknown = sin valor, no utilizable.
enum class ParamStatus { Confirmed, Measured, Assumed, Pending, Unknown };

/// Tipo de incertidumbre (§9): presupuesto de error o dispersión 1σ de las medidas.
enum class SigmaKind { Budget, Dispersion1Sigma };

/// De dónde sale la posición de un punto de referencia (§4.3). Lo rellena el enlace con la serie.
enum class ReferenceOrigin { Json, Session, Manual, Derived };

// ---------------------------------------------------------------------------------------------------------------------
// PARÁMETROS DE UNA CÁMARA

/// Parámetro con incertidumbre (escala y giro). Todos los campos vienen del JSON.
struct Param
{
    double value = 0.0;
    std::optional<double> sigma;                // ausente = desconocida
    std::optional<SigmaKind> sigma_kind;        // presente si y solo si hay sigma
    ParamStatus status = ParamStatus::Unknown;
    std::optional<std::string> measured_on;     // AAAA-MM-DD; ausente = fecha desconocida
    std::string source;                         // de dónde sale el valor
};

/// Validez de los valores: provisionales hasta la calibración del ROA con el sistema óptico nuevo.
struct Validity
{
    std::string status;   // "provisional" o "final"
    std::string note;
};

/// Punto de referencia, en píxeles de SENSOR completo (§4).
struct ReferencePoint
{
    std::optional<double> x_px, y_px;           // ausentes si status == Unknown o si equals_sensor_center
    std::optional<double> radius_px;            // solo field_stop
    bool equals_sensor_center = false;          // alias derivado del centro del sensor (receiver_axis)
    ParamStatus status = ParamStatus::Unknown;
    std::optional<std::string> measured_on;
    std::string source;

    /// true si el punto tiene posición: no es Unknown y tiene coordenadas o es el alias del centro.
    bool usable() const noexcept
    {
        return status != ParamStatus::Unknown && (equals_sensor_center || (x_px.has_value() && y_px.has_value()));
    }
};

/// Campo del C-SPAD y su offset respecto a receiver_axis (§4.4). Solo la cámara del receptor.
struct CSpad
{
    std::array<double, 2> field_arcsec = {0.0, 0.0};   // 73 x 73 (ROA, 16/12/2026)
    double offset_daz_cos_el_arcsec = 0.0;             // valor de partida del offset, en unidades del cielo
    double offset_del_arcsec = 0.0;
    ParamStatus status = ParamStatus::Unknown;         // estado del campo
    std::optional<std::string> measured_on;
    std::string source;
    std::optional<double> field_sigma_arcsec;          // incertidumbre del campo; ausente = desconocida
    ParamStatus offset_status = ParamStatus::Assumed;  // estado del offset
    std::optional<std::string> offset_measured_on;     // AAAA-MM-DD; ausente = fecha desconocida
    std::string offset_source;
};

/// Calibración de una cámara: una entrada de "cameras" del JSON.
struct CameraCalibration
{
    std::string camera_id;
    std::string description;
    int sensor_width_px = 0;
    int sensor_height_px = 0;
    std::optional<double> pixel_um;                    // informativo
    // Patrón de color en el sensor (Mono = ninguno). Hace falta para comprobar color / monocromo al enlazar (§12).
    frame_source::PixelFormat sensor_pattern = frame_source::PixelFormat::Mono;
    ParamStatus pattern_status = ParamStatus::Unknown;
    frame_source::FlipMode acquisition_flip = frame_source::FlipMode::None;
    bool mirrored = false;
    Param arcsec_per_px;
    Param roll_deg;
    Validity validity;
    std::string default_reference;
    std::map<std::string, ReferencePoint> reference_points;
    std::optional<CSpad> cspad;                        // solo la cámara con receiver_axis
};

// ---------------------------------------------------------------------------------------------------------------------
// CARGA

/// Un error o un aviso de la carga. `where` es la ruta del campo ("ASI585MC.roll_deg.sigma_kind"); para los
/// problemas del fichero entero vale "$", "schema_version" o "cameras".
struct Issue
{
    std::string where;
    std::string message;
};

struct LoadResult;

/// Conjunto de calibraciones cargadas, por camera_id.
class CalibrationSet
{
public:
    using CameraMap = std::map<std::string, CameraCalibration, std::less<>>;

    /// Carga y valida el JSON de calibraciones (§10). No lanza excepciones.
    static LoadResult load_text(std::string_view json_text) noexcept;

    /// Lee el fichero y lo carga con load_text. No lanza excepciones.
    static LoadResult load_file(const std::filesystem::path& path) noexcept;

    /// La calibración de esa cámara, o nullptr si no hay (modo solo píxeles, §12).
    const CameraCalibration* find(std::string_view camera_id) const noexcept;

    /// Número de cámaras cargadas.
    std::size_t size() const noexcept { return cameras_.size(); }

private:
    CameraMap cameras_;
};

/// Resultado de una carga: todos los errores y avisos, no solo el primero. Una cámara con errores no se carga y las
/// demás sí. `set` está vacío solo si falla el fichero entero (JSON mal formado, versión ajena, sin "cameras").
struct LoadResult
{
    std::optional<CalibrationSet> set;
    std::vector<Issue> errors;
    std::vector<Issue> warnings;
};

} // namespace degoras::calibration
