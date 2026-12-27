/// @file tracking_machine.hpp
/// Máquina de estados del seguimiento (docs/diseno/estados.md; arquitectura.md D7). Función de transición pura: recibe
/// un StepInput por intento de lectura y devuelve un StepResult. Sin reloj, sin hilos, sin Qt; ninguna función lanza.
///
/// Los tipos de entrada y salida (StepInput, StepResult, Counters, ...) son los de libs/result, en el espacio tracking.

#pragma once

// C++ INCLUDES
#include <cstdint>      // std::uint64_t
#include <optional>     // std::optional
#include <string>       // std::string
#include <utility>      // std::pair
#include <vector>       // std::vector

// PROJECT INCLUDES
#include "degoras/result/tracking_types.hpp"

// NAMESPACES
namespace degoras::tracking
{

/// Parámetros de la máquina (estados.md §4.5 y §11). Todos los valores son SUPUESTO configurables, a validar en
/// docs/experimentos/ (§4.5, [Decidido]).
struct Params
{
    int confirm_frames = 3;                       // M (§4.1)
    int settle_frames = 3;                        // S (§4.3)
    int post_signal_holdoff_frames = 3;           // fotogramas entregados (Ok) tras desactivarse la señal (§4.3)
    std::optional<int> lose_frames = 5;           // N (§4.2); vacío = sin límite (modo haz, §4.5 y §7.5)
    int unstable_timeout_frames = 40;             // §4.3
    int max_gap_for_jump = 2;                     // G (§5.2)
    double jump_threshold_arcsec = 5.0;           // J (§4.5)
    double confirm_radius_arcsec = 5.0;           // por defecto igual que J (§4.5)
    std::optional<int> stale_after_frames;        // vacío = no caduca por fotogramas (requisito ROA 05/12; §7.1)
    std::optional<double> stale_after_s;          // vacío = no caduca por tiempo; con los dos definidos, caduca el primero (O)
    std::optional<double> jump_threshold_px;      // solo sin escala utilizable (§4.5, §4.6)
    std::optional<double> confirm_radius_px;
    /// SUPUESTO: §7.1 usa «el periodo configurado» para derivar age_s cuando la hora es Unknown, pero §11 no lo incluye
    /// en Params. Se añade aquí; vacío = sin periodo (entonces age_s queda ausente sin hora).
    std::optional<double> frame_period_s;

    /// Valores iniciales de §4.5 para el modo (estrellas 3/5, satélite 5/10, haz 3/sin límite).
    static Params defaults(Mode mode) noexcept;
};

class TrackingMachine
{
public:
    /// Los parámetros imposibles (por ejemplo confirm_frames < 1) se corrigen y se avisan en `warnings` de cada paso.
    TrackingMachine(Mode mode, Params params) noexcept;

    /// Un paso por intento de lectura (§2). No lanza: ante un fallo interno devuelve el estado conservado.
    StepResult step(const StepInput& input) noexcept;

    /// §9.2 [Propuesta]: reemplaza el desvío del vector retenido; la frescura, la edad y el índice de origen no cambian.
    /// Sin vector no hace nada. Un desvío con valores no finitos se ignora.
    void rebind(const calibration::Deviation& deviation) noexcept;

    Mode mode() const noexcept { return mode_; }
    const Params& params() const noexcept { return params_; }

private:
    struct Frame;   // clasificación del fotograma del paso (en el .cpp)

    struct Held
    {
        TrackedVector vector;                          // el último vector bueno; su freshness es la del último paso
        std::optional<frame_source::FrameTime> time;   // hora del fotograma de origen
    };

    StepResult step_impl(const StepInput& in);
    StepResult build_result(bool link_lost, InputStatus input) const;
    void apply_reset(ResetReason reason);
    void search_step(const Frame& f);      // Searching y Lost: confirmar (§4.1)
    void tracking_step(const Frame& f);    // §4.2 y §4.3 (entrada)
    void unstable_step(const Frame& f);    // §4.3
    void register_failure(const Frame& f);
    void enter_tracking(const Frame& f);
    void enter_unstable(std::uint8_t causes, bool signal_active);
    void enter_lost(LostCause cause);

    Mode mode_;
    Params params_;
    std::vector<std::string> param_warnings_;

    // Estado del seguimiento
    TrackState state_ = TrackState::Searching;
    SessionState session_ = SessionState::Running;
    std::uint8_t causes_ = 0;                      // máscara de UnstableCause (solo con state_ == Unstable)
    LostCause lost_cause_ = LostCause::None;
    Counters counters_;
    int fail_no_image_ = 0;                        // de los miss_count actuales, cuántos fueron Corrupt o Timeout
    int fail_series_ = 0;                          // ... y cuántos series_inconsistent
    std::optional<Held> held_;
    bool fresh_now_ = false;                       // el vector de este paso se midió en él

    // Historial entre pasos
    std::optional<std::uint64_t> last_index_;
    std::optional<frame_source::FrameTime> last_time_;
    bool prev_signal_active_ = false;
    std::optional<std::pair<double, double>> prev_centroid_;   // último fotograma con candidata (§5.1)
    std::uint64_t prev_cand_index_ = 0;
    JumpCheck jump_check_ = JumpCheck::ArcsecScale;
};

}   // namespace degoras::tracking
