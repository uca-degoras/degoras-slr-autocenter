/// @file frame_result.hpp
/// Estructura de salida de un fotograma (docs/diseno/contrato_salida.md §2). Los nombres y los campos son los del
/// contrato; lo único que cambia es el prefijo `degoras::` del espacio de nombres, como en `calibration`. Esta cabecera
/// no incluye nlohmann-json.

#pragma once

// C++ INCLUDES
#include <cstdint>      // std::uint8_t, std::uint64_t
#include <optional>     // std::optional
#include <string>       // std::string
#include <vector>       // std::vector

// PROJECT INCLUDES
#include "degoras/calibration/bind.hpp"    // calibration::Deviation, ParamStatus, ReferenceOrigin, DazReason...
#include "degoras/result/tracking_types.hpp"
#include "frame_source/frame_source.hpp"   // frame_source::TimeQuality

// NAMESPACES
namespace degoras::result
{

/// Offset de apuntado del haz, en unidades del cielo (como el desvío de la salida). Parámetro de la sesión.
struct AimOffsetOutput
{
    double daz_cos_el = 0.0;   // arcsec
    double del = 0.0;          // arcsec
};

/// Motivo de ausencia de la corrección del haz (mismo estilo que calibration::DazReason).
enum class CorrectionReason
{
    None,            // corrección calculada
    NoBeam,          // el haz no se ve en este fotograma
    NoTarget,        // no hay objeto detectado (ni posición del objeto de la que partir)
    NoCalibration    // sin calibración utilizable y offset de apuntado distinto de (0, 0)
};

/// Detección del haz láser (secundaria en Satellite/Stars o principal en Beam; estados.md §7.5).
struct LaserBeamOutput
{
    bool beam_seen = false;
    std::optional<double> tip_x_px;     // punta del cono, en píxeles del fotograma; vacío si beam_seen == false
    std::optional<double> tip_y_px;
    std::optional<double> aim_x_px;     // punto de apuntado = objeto + offset, en píxeles del fotograma
    std::optional<double> aim_y_px;
    AimOffsetOutput aim_offset_arcsec;  // copia del offset configurado (por defecto 0, 0)
    std::optional<calibration::Deviation> correction;   // de la punta al punto de apuntado; vacío si correction_reason != None
    CorrectionReason correction_reason = CorrectionReason::NoBeam;
};

/// Detección puntual de una estrella de campo.
struct StarDetection
{
    double x_px = 0.0;
    double y_px = 0.0;
    std::optional<double> fwhm_px;
};

/// Brillo y nitidez del objetivo.
struct TargetMetrics
{
    std::optional<double> fwhm_px;
    std::optional<double> fwhm_arcsec;   // vacío si no hay escala utilizable
    std::optional<double> peak_adu;      // escala RAW8 (0–255) o reescalada de 16 bits de dpot (×257, 0–65535)
    bool saturated = false;
};

/// Punto de referencia usado y pedido (calibracion.md §4.3 y §11).
struct ReferenceOutput
{
    std::string name;                            // la usada: "sensor_center", "field_stop", "receiver_axis", "frame_center", "manual"
    std::optional<std::string> requested_name;   // la pedida, si no se pudo usar
    calibration::ParamStatus status = calibration::ParamStatus::Unknown;
    calibration::ReferenceOrigin origin = calibration::ReferenceOrigin::Derived;
    double x_px = 0.0;                           // en píxeles de este fotograma (ya recortado y reducido)
    double y_px = 0.0;
    std::optional<double> radius_px;             // solo con field_stop
};

/// Vector de desvío listo para enviar o guardar.
struct VectorOutput
{
    double dx_px = 0.0;                          // objeto − referencia
    double dy_px = 0.0;
    double centroid_x_px = 0.0;
    double centroid_y_px = 0.0;

    std::optional<double> dAzCosEl_arcsec;
    std::optional<double> dEl_arcsec;
    std::optional<double> dAz_arcsec;            // vacío si no se puede calcular
    calibration::DazReason daz_reason = calibration::DazReason::CalibrationWithheld;
    bool arcsec_unreliable = false;              // true con MismatchAccepted (estados.md §8 fila 16)

    tracking::Freshness freshness = tracking::Freshness::Fresh;
    std::uint64_t source_frame_index = 0;
    std::uint64_t age_frames = 0;
    std::optional<double> age_s;
    bool stale = false;

    bool far_from_center = false;                // aproximación plana (calibracion.md §8.4)
};

/// Todo el resultado de analizar un fotograma.
struct FrameResult
{
    // 1. Identificación y hora
    std::string camera_id;
    tracking::Mode mode = tracking::Mode::Stars;
    std::uint64_t frame_index = 0;
    std::optional<std::string> timestamp_utc;    // ISO-8601; vacío si no se conoce la hora
    frame_source::TimeQuality time_quality = frame_source::TimeQuality::Unknown;

    // 2. Sesión, imagen, seguimiento y señales externas
    tracking::SessionState session_state = tracking::SessionState::Running;
    tracking::InputStatus input_status = tracking::InputStatus::Ok;
    tracking::TrackState track_state = tracking::TrackState::Searching;
    std::uint8_t unstable_causes_mask = 0;
    std::vector<std::string> unstable_causes;    // "MountSignal", "Jump", "Blur", "GlobalChange", "Settling"
    tracking::LostCause lost_cause = tracking::LostCause::None;
    tracking::MountSignalStatus mount_signal = tracking::MountSignalStatus::NotConfigured;
    bool mount_link_lost = false;
    tracking::LaserFiringStatus laser_firing = tracking::LaserFiringStatus::NotConfigured;

    // 3. Contadores y transición
    tracking::Counters counters;
    std::optional<tracking::Transition> transition;

    // 4. Calibración y referencia
    calibration::CalibrationState calibration_state = calibration::CalibrationState::Missing;
    bool calibration_provisional = true;
    ReferenceOutput reference;

    // 5. Vector principal (vacío mientras Searching sin detección previa)
    std::optional<VectorOutput> vector;

    // 6. Opcionales
    std::optional<TargetMetrics> target_metrics;
    LaserBeamOutput laser_beam;
    std::vector<StarDetection> stars;

    // 7. Diagnóstico
    tracking::JumpCheck jump_check = tracking::JumpCheck::ArcsecScale;
    std::vector<std::string> warnings;
};

}   // namespace degoras::result
