// Núcleo común (interno) de las dos señales. mount y laser_firing siguen las mismas reglas (senales_externas.md §4),
// así que se implementan una vez y MountSignal / LaserFiring son adaptadores finos que traducen el resultado.

#pragma once

// C++ INCLUDES
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// PROJECT INCLUDES
#include "degoras/mount_signal/mount_signal.hpp"

// NAMESPACES
namespace degoras::mount_signal::detail
{

struct RawReading
{
    bool configured = false;
    bool active = false;      // ya tiene en cuenta el corte: con link_lost es siempre false
    bool link_lost = false;
};

class SignalCore
{
public:
    virtual ~SignalCore() = default;
    virtual RawReading read(const frame_source::FrameTime& time, std::uint64_t index) noexcept = 0;
    virtual void reset() noexcept = 0;
    virtual SignalStats stats() const noexcept = 0;
    virtual std::vector<std::string> warnings() const noexcept = 0;
};

/// Avisos acotados (los 64 últimos). No lanza.
class WarningLog
{
public:
    void add(std::string text) noexcept;
    std::vector<std::string> all() const noexcept;
    void clear() noexcept { items_.clear(); }

private:
    std::vector<std::string> items_;
};

/// Las tres implementaciones. Las manuales y por mensajes heredan también del control, para compartir su vida con
/// un shared_ptr.
std::shared_ptr<SignalCore> make_unconfigured_core(std::vector<std::string> warnings = {}) noexcept;
std::shared_ptr<SignalCore> make_manual_core(std::shared_ptr<ManualControl>& control) noexcept;
std::shared_ptr<SignalCore> make_message_core(SignalId id, SignalParams params, std::shared_ptr<Clock> clock,
                                              std::shared_ptr<MessageSink>& sink) noexcept;
std::shared_ptr<SignalCore> make_script_core(SignalId id, const std::filesystem::path& path) noexcept;
/// Mismo guion, pero con el texto ya en memoria (senales_externas.md §5). Mismas reglas que con fichero.
std::shared_ptr<SignalCore> make_script_core_from_text(SignalId id, std::string_view text) noexcept;

/// SUPUESTO: se aceptan horas estrictamente posteriores a 1970-01-01T00:00:00Z (así una hora sin inicializar, SysTime{},
/// cuenta como imposible) y anteriores a 2200-01-01; fuera de ese rango (o con desbordamiento posible) la hora se
/// considera imposible.
bool utc_in_range(std::chrono::system_clock::time_point t) noexcept;

/// Valor absoluto de la incertidumbre de un fotograma, acotado a 24 h (SUPUESTO): evita desbordar la hora y el UB de
/// negar el mínimo representable.
inline std::chrono::nanoseconds clamp_uncertainty(std::chrono::nanoseconds u) noexcept
{
    constexpr std::chrono::nanoseconds kMax = std::chrono::hours(24);
    if (u.count() < -kMax.count() || u.count() > kMax.count())
        return kMax;
    return u.count() < 0 ? -u : u;
}

/// Hora UTC del texto «2026-10-28T19:18:06.105Z» (milisegundos opcionales). False si no es válida o si el año queda fuera
/// de 1970 ≤ año < 2200 (se comprueba antes de calcular nada, sin desbordar).
bool parse_utc(const std::string& text, std::chrono::system_clock::time_point& out) noexcept;

}   // namespace degoras::mount_signal::detail
