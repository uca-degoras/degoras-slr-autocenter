/// @file tracking_types.hpp
/// Tipos de datos del seguimiento (docs/diseno/estados.md §11). Se declaran en el target `result` y no en `core`
/// para evitar el ciclo core -> result -> core (arquitectura.md D7). Aquí no hay lógica: la `TrackingMachine` y sus
/// `Params` van en `libs/core`.

#pragma once

// C++ INCLUDES
#include <cstdint>      // std::uint8_t, std::uint64_t
#include <optional>     // std::optional
#include <string>       // std::string
#include <vector>       // std::vector

// PROJECT INCLUDES
#include "degoras/calibration/bind.hpp"    // calibration::Deviation, calibration::CalibrationState
#include "frame_source/frame_source.hpp"   // frame_source::ReadStatus, frame_source::FrameTime

// NAMESPACES
namespace degoras::tracking
{

// ---------------------------------------------------------------------------------------------------------------------
// ENUMERACIONES

enum class TrackState { Searching, Tracking, Unstable, Lost };
enum class SessionState { Running, Finished, Failed };
enum class Mode { Stars, Satellite, Beam };

/// Señal de montura (estados.md §6). El corte del enlace va aparte (`mount_link_lost`, §6.2).
enum class MountSignalStatus { NotConfigured, Inactive, Active };

/// Señal informativa de disparo láser (estados.md §6.4). Valores [Propuesta] de senales_externas.md §4.
enum class LaserFiringStatus { NotConfigured, Inactive, Active };

enum class Freshness { Fresh, Held };
enum class InputStatus { Ok, NoImage, Finished, Failed };
enum class LostCause { None, TargetNotFound, NoImage, SeriesInconsistent, UnstableTimeout };
enum class JumpCheck { ArcsecScale, PixelThreshold, Disabled };   // Disabled siempre con aviso visible (§4.5)

/// Causas de Unstable, como máscara de bits. El 2 queda libre (era MountLinkLost).
enum class UnstableCause : std::uint8_t { MountSignal = 1, Jump = 4, Blur = 8, GlobalChange = 16, Settling = 32 };

enum class ResetReason { NewSeries, ModeChange, GeometryChange, Operator };

// ---------------------------------------------------------------------------------------------------------------------
// ENTRADA Y SALIDA DE UN PASO

/// Detección candidata con su desvío completo ya calculado por `calibration` (la máquina nunca convierte, §1).
struct Candidate
{
    double x_px = 0.0;   // centroide en píxeles del fotograma (reducido si reduction_k > 1)
    double y_px = 0.0;
    calibration::Deviation deviation;
};

struct StepInput
{
    frame_source::ReadStatus read = frame_source::ReadStatus::Ok;
    std::uint64_t index = 0;
    std::optional<frame_source::FrameTime> time;
    std::optional<Candidate> candidate;               // solo con read == Ok
    bool blur_flag = false;
    bool global_change_flag = false;
    bool series_inconsistent = false;
    MountSignalStatus mount = MountSignalStatus::NotConfigured;
    bool mount_link_lost = false;                     // corte del enlace > mount_link_timeout (§6.2)
    std::optional<double> scale_arcsec_per_px;        // ausente: sin escala utilizable
    calibration::CalibrationState calibration = calibration::CalibrationState::Missing;
    std::optional<ResetReason> reset;
};

struct TrackedVector
{
    double centroid_x_px = 0.0;                       // expuesto: el llamante recalcula el desvío desde aquí (§9.2)
    double centroid_y_px = 0.0;
    calibration::Deviation deviation;                 // sky ausente si se retienen arcsec (§7.4)
    Freshness freshness = Freshness::Fresh;
    std::uint64_t source_frame_index = 0;
    std::uint64_t age_frames = 0;
    std::optional<double> age_s;
    bool stale = false;
};

/// Contadores internos de la máquina [Propuesta]; se registran y se ven en la GUI.
struct Counters
{
    int confirm_count = 0;
    int miss_count = 0;
    int stable_count = 0;
    int holdoff_remaining = 0;
    std::uint64_t unstable_elapsed_frames = 0;
    std::uint64_t dropped = 0;
    std::uint64_t resets = 0;
};

struct Transition
{
    TrackState from = TrackState::Searching;
    TrackState to = TrackState::Searching;
    std::uint8_t unstable_causes = 0;                 // máscara de UnstableCause
    LostCause lost_cause = LostCause::None;
    std::optional<ResetReason> reset;
};

struct StepResult
{
    TrackState state = TrackState::Searching;
    std::uint8_t unstable_causes = 0;                 // máscara de UnstableCause
    LostCause lost_cause = LostCause::None;
    SessionState session = SessionState::Running;
    InputStatus input = InputStatus::Ok;
    bool mount_link_lost = false;                     // §6.2
    std::optional<TrackedVector> vector;              // ausente si nunca hubo uno (I3)
    JumpCheck jump_check = JumpCheck::ArcsecScale;    // Disabled -> warnings no vacío, nunca en silencio
    std::vector<std::string> warnings;                // avisos visibles de este paso (§4.5)
    Counters counters;
    std::optional<Transition> transition;             // ausente si no hubo transición en este paso
};

}   // namespace degoras::tracking
