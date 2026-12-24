/// @file bind.hpp
/// Enlace de una calibración con una serie y conversión de píxeles a cielo (docs/diseno/calibracion.md §2, §4–§6,
/// §8 y §12). Envuelve pointing::CameraModel / frameToMount de dpot sin modificarlos. Ninguna función lanza.

#pragma once

// C++ INCLUDES
#include <optional>     // std::optional
#include <string>       // std::string
#include <utility>      // std::pair
#include <vector>       // std::vector

// PROJECT INCLUDES
#include "degoras/calibration/calibration.hpp"
#include "frame_source/frame_source.hpp"   // frame_source::SeriesInfo
#include "pointing/camera_model.h"         // dpot::pointing::CameraModel

// NAMESPACES
namespace degoras::calibration
{

// ---------------------------------------------------------------------------------------------------------------------
// ENUMERACIONES

/// De dónde sale la elevación (§8.1). Se marca siempre en el resultado.
enum class ElevationSource { Computed, Encoder, Manual };

/// Por qué falta dAz (§8.2). InvalidInput no está en §11: cubre el centroide o el resultado no finitos (SUPUESTO).
enum class DazReason { None, ElevationUnavailable, NearZenith, CalibrationWithheld, InvalidInput };

/// Estado del enlace (§12). Ready = «Bound». InvalidOptions no está en §11: cubre `reduction_k` < 1, que §13 llama
/// «error de configuración» sin decir qué estado le corresponde (SUPUESTO).
enum class CalibrationState
{
    Ready,               // arcsec publicables
    Missing,             // el camera_id no figura en el JSON: solo píxeles
    Mismatch,            // la serie no casa con la calibración: arcsec retenidos
    MismatchAccepted,    // accept_mismatch explícito: arcsec publicados y marcados como no fiables
    ReferenceUnusable,   // el punto elegido es unknown o no existe: error de configuración
    InvalidOptions       // opciones de enlace imposibles (reduction_k < 1): arcsec retenidos
};

// ---------------------------------------------------------------------------------------------------------------------
// ENLACE

struct BindOptions
{
    int reduction_k = 1;                                        // §6
    std::string reference;                                      // vacío = default_reference
    std::optional<std::pair<double, double>> manual_reference;  // punto manual, en px del fotograma, sin persistir
    /// Posición del diafragma medida en la sesión, en px de SENSOR completo; manda sobre el valor de partida (§7).
    struct FieldStop
    {
        double x_px = 0.0;
        double y_px = 0.0;
        std::optional<double> radius_px;
    };
    std::optional<FieldStop> session_field_stop;
    /// Offset del centro del C-SPAD de la sesión (dAz·cos El, dEl) respecto a receiver_axis, en arcsec del cielo y con
    /// el signo del desvío (centro del C-SPAD − eje, D2). Manda sobre el del JSON y no lo modifica ni se guarda (§4.4).
    /// Solo afecta a la referencia receiver_axis de una cámara con bloque cspad.
    std::optional<std::pair<double, double>> cspad_offset_arcsec;
    bool accept_mismatch = false;                               // §12
    double max_elevation_for_daz_deg = 85.0;                    // §8.3 (el umbral es inclusivo)
};

/// Calibración enlazada con una serie. `model` solo existe con estado Ready o MismatchAccepted.
struct BoundCalibration
{
    CalibrationState state = CalibrationState::Missing;
    std::string camera_id;
    std::vector<std::string> reasons;    // por qué Missing / Mismatch / ReferenceUnusable / InvalidOptions
    std::vector<std::string> warnings;   // p. ej. punto de referencia fuera del fotograma
    std::string reference_name;          // la referencia que se usa (§4.3)
    std::optional<std::string> reference_requested;   // la pedida, si no se pudo usar (ReferenceUnusable o recorte que no cabe)
    ParamStatus reference_status = ParamStatus::Unknown;
    ReferenceOrigin reference_origin = ReferenceOrigin::Derived;
    bool provisional = true;             // validity.status != "final" (sin validity, provisional)
    int reduction_k = 1;
    double ref_x_px = 0.0;               // en píxeles del fotograma (tras recorte y reducción)
    double ref_y_px = 0.0;
    /// Modelo de dpot con la escala ya multiplicada por k y el eje en la referencia.
    std::optional<dpot::pointing::CameraModel> model;
};

/// Enlaza la calibración de `series.camera_id` con la serie. Sin entrada en el JSON: Missing y referencia
/// `frame_center` (o el punto manual). No lanza.
BoundCalibration bind(const CalibrationSet& set, const frame_source::SeriesInfo& series,
                      const BindOptions& options) noexcept;

// ---------------------------------------------------------------------------------------------------------------------
// CONVERSIÓN

struct Elevation
{
    double rad = 0.0;
    ElevationSource source = ElevationSource::Computed;
};

/// Desvío en el cielo. Ausentes todos los valores si no hay modelo o la entrada no es finita.
struct SkyOffset
{
    std::optional<double> dAzCosEl_arcsec;   // ángulo real sobre el cielo
    std::optional<double> dEl_arcsec;
    std::optional<double> dAz_arcsec;        // dAzCosEl / cos(El); ausente con daz_reason != None
    DazReason daz_reason = DazReason::CalibrationWithheld;
    std::optional<ElevationSource> elevation_source;   // la de la elevación usada, si dAz se calculó (SUPUESTO)
};

/// Desvío (x, y) − referencia, en px del fotograma (reducido si reduction_k > 1), convertido a cielo. No lanza.
SkyOffset to_sky(const BoundCalibration& bound, double x, double y, const std::optional<Elevation>& elevation,
                 const BindOptions& options) noexcept;

/// Desvío de un centroide respecto a la referencia: en píxeles y, si la calibración lo permite, en arcsec.
struct Deviation
{
    double dx_px = 0.0;                               // centroide − referencia, en píxeles del fotograma
    double dy_px = 0.0;
    std::string reference_used;                       // §4.3
    std::optional<std::string> reference_requested;   // la pedida, si no se pudo usar (ReferenceUnusable o recorte que no cabe)
    std::optional<SkyOffset> sky;                     // ausente sin modelo o con centroide no finito
};

/// Llama a `to_sky` y añade los píxeles y la referencia. No lanza.
Deviation to_deviation(const BoundCalibration& bound, double x, double y, const std::optional<Elevation>& elevation,
                       const BindOptions& options) noexcept;

/// Inversa de §2.2 (§4.4): de (dAz·cos El, dEl) en arcsec a (dx, dy) en píxeles del fotograma (tras recorte y reducción,
/// con la escala ×k, el giro y `mirrored` del modelo enlazado; dy > 0 es hacia abajo). Es un desplazamiento, no una
/// posición. Vacía sin modelo (Missing, Mismatch, ...) o con una entrada o un resultado no finitos. No lanza.
std::optional<std::pair<double, double>> sky_to_px(const BoundCalibration& bound, double dAzCosEl_arcsec,
                                                   double dEl_arcsec) noexcept;

/// Desvío del punto «from» respecto al punto «to» (from − to, como objeto − referencia, D2), con la misma regla de
/// robustez que to_deviation: sin modelo o con algún valor no finito, solo píxeles (sky ausente) y sin lanzar. Las
/// coordenadas están en píxeles del fotograma. `reference_used` lo indica quien llama (la salida del haz usa
/// "aim_point"); `reference_requested` queda vacío.
Deviation deviation_between(const BoundCalibration& bound, double x_from, double y_from, double x_to, double y_to,
                            const std::optional<Elevation>& elevation, const BindOptions& options,
                            std::string reference_used = {}) noexcept;

// ---------------------------------------------------------------------------------------------------------------------
// INCERTIDUMBRE (§9)

/// Cota informativa del error de la calibración (no es un intervalo de confianza).
struct CalibrationBound
{
    double sigma_arcsec = 0.0;   // sqrt(sigma_giro² + sigma_escala²) para el desvío dado; NaN si el desvío no es finito
    bool complete = false;       // false si falta alguna sigma: entonces sigma_arcsec es una cota inferior
    bool statistical = false;    // true solo si todas las sigma usadas son dispersion_1sigma
};

/// Cota de §9.1 para un desvío de `offset_arcsec` en el cielo (su módulo). No lanza.
CalibrationBound calibration_bound(const CameraCalibration& calibration, double offset_arcsec) noexcept;

}   // namespace degoras::calibration
