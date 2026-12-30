/// @file mount_signal.hpp
/// Señales externas: señal de montura («aplicando offsets / en tránsito») y laser_firing (docs/diseno/senales_externas.md
/// §5 y §6; arquitectura.md §7). Sin Qt. Ninguna función lanza: el fallo es un estado.
///
/// Los tipos de estado (tracking::MountSignalStatus, tracking::LaserFiringStatus) son los de libs/result.

#pragma once

// C++ INCLUDES
#include <chrono>       // std::chrono::*
#include <cstdint>      // std::uint64_t
#include <filesystem>   // std::filesystem::path
#include <memory>       // std::unique_ptr, std::shared_ptr
#include <string>       // std::string
#include <string_view>  // std::string_view
#include <vector>       // std::vector

// PROJECT INCLUDES
#include "degoras/result/tracking_types.hpp"
#include "frame_source/frame_source.hpp"

// NAMESPACES
// SUPUESTO: el contrato escribe «mount_signal»; se usa degoras::mount_signal como en degoras::calibration y
// degoras::result.
namespace degoras::mount_signal
{

/// Qué señal. Por ahora, estas dos (senales_externas.md §1).
enum class SignalId { Mount, LaserFiring };

/// Un mensaje ya interpretado (formato de §3.6). Lo produce el transporte (§3.5) o la simulación (§6).
struct SignalMessage
{
    SignalId signal = SignalId::Mount;
    bool active = false;
    std::chrono::system_clock::time_point utc{};   // hora a la que se refiere el estado
    std::uint64_t seq = 0;
};

/// Reloj inyectable (arquitectura.md §7; senales_externas.md §5). En producción envuelve a steady_clock y a
/// system_clock; en los tests es un reloj controlado.
class Clock
{
public:
    virtual ~Clock() = default;
    /// Reloj monótono: con él se mide el corte del enlace (§3.3).
    virtual std::chrono::steady_clock::time_point now() const noexcept = 0;
    /// SUPUESTO: §5 solo define now(), pero la regla 7 de §3.4 (mensaje «tardío») compara la llegada con la hora UTC
    /// del mensaje y eso necesita la hora UTC actual. Se añade esta segunda lectura; por defecto, system_clock.
    virtual std::chrono::system_clock::time_point utc_now() const noexcept { return std::chrono::system_clock::now(); }
};

/// Reloj real: steady_clock y system_clock.
std::shared_ptr<Clock> make_system_clock() noexcept;

struct SignalParams
{
    std::chrono::milliseconds link_timeout{1000};   // mount_link_timeout (estados.md §4.5, [Propuesta])
    std::chrono::milliseconds history{5000};        // signal_history_s (§3.4 regla 5, SUPUESTO)
    std::chrono::milliseconds max_delay{250};       // max_signal_delay_s (§3.4 regla 7, SUPUESTO)
};

/// Lo que se devuelve para un fotograma.
struct MountReading
{
    tracking::MountSignalStatus status = tracking::MountSignalStatus::NotConfigured;
    bool link_lost = false;   // corte del enlace > link_timeout (estados.md §6.2)
};

/// Estadísticas para diagnóstico (no entran en el contrato de salida).
/// SUPUESTO sobre qué cuenta cada una:
///  - received: mensajes aplicados al historial; discarded: todo lo que se descartó (mal formado, de otra señal, hora
///    imposible, duplicado o fuera de orden). received + discarded = mensajes entregados (push + push_malformed).
///  - duplicated y out_of_order son subconjuntos de discarded.
///  - gaps: mensajes que faltan por saltos de `seq` (un salto de 3 a 6 suma 2).
///  - late: mensajes aplicados que llegaron con más de max_delay de retraso respecto a su hora UTC.
struct SignalStats
{
    std::uint64_t received = 0, discarded = 0, duplicated = 0, out_of_order = 0, gaps = 0, late = 0;
};

/// Señal de montura. Clase abstracta; las implementaciones están en §6.
class MountSignal
{
public:
    virtual ~MountSignal() = default;

    /// Estado que aplica al fotograma de hora `time` (reglas de §3.4). Nunca lanza.
    /// Sin señal configurada: {NotConfigured, false}. Sin hora (quality == Unknown): último valor recibido.
    virtual MountReading read(const frame_source::FrameTime& time, std::uint64_t index) noexcept = 0;

    virtual void reset() noexcept = 0;                    // nueva sesión o cambio de serie
    virtual SignalStats stats() const noexcept = 0;
    /// SUPUESTO: §5 dice que un error de configuración o un mensaje tardío se avisa, pero no dice dónde. Se devuelven
    /// aquí (acotados a los 64 últimos).
    virtual std::vector<std::string> warnings() const noexcept = 0;
};

/// Señal informativa. Mismas reglas; no devuelve indicador de corte (§4): con el enlace cortado da Inactive.
/// No cambia el estado del objetivo (estados.md §6.4): por eso no hay nada en ella que la máquina pueda consumir salvo
/// el campo informativo laser_firing.
class LaserFiring
{
public:
    virtual ~LaserFiring() = default;
    virtual tracking::LaserFiringStatus read(const frame_source::FrameTime& time, std::uint64_t index) noexcept = 0;
    virtual void reset() noexcept = 0;
    virtual SignalStats stats() const noexcept = 0;
    virtual std::vector<std::string> warnings() const noexcept = 0;
};

/// Entrada de mensajes para la implementación «por mensajes» (la usa el transporte real o los tests).
class MessageSink
{
public:
    virtual ~MessageSink() = default;
    virtual void push(const SignalMessage&) noexcept = 0;   // seguro desde otro hilo
    virtual void push_malformed() noexcept = 0;             // línea no interpretable (§3.6)
};

/// Control manual (GUI o tests): seguro desde cualquier hilo.
class ManualControl
{
public:
    virtual ~ManualControl() = default;
    virtual void set_active(bool active) noexcept = 0;
};

// Resultados de las fábricas que dan acceso a su control.
struct ManualMount  { std::unique_ptr<MountSignal> signal; std::shared_ptr<ManualControl> control; };
struct MessageMount { std::unique_ptr<MountSignal> signal; std::shared_ptr<MessageSink> sink; };
struct ManualLaser  { std::unique_ptr<LaserFiring> signal; std::shared_ptr<ManualControl> control; };
struct MessageLaser { std::unique_ptr<LaserFiring> signal; std::shared_ptr<MessageSink> sink; };

// Fábricas (§6). Todas son noexcept. Con un error de configuración devuelven una señal NotConfigured y un aviso
// (warnings()), nunca un puntero nulo (salvo falta de memoria, que no se puede evitar sin lanzar).
std::unique_ptr<MountSignal> make_unconfigured_mount() noexcept;
ManualMount                  make_manual_mount() noexcept;
/// `clock` se acepta por la firma de §5 pero no se usa: el guion mide el corte sobre la hora del fotograma (§6).
std::unique_ptr<MountSignal> make_scripted_mount(std::filesystem::path events,
                                                 std::shared_ptr<Clock> clock = nullptr) noexcept;
/// Mismo guion que `make_scripted_mount`, con el texto de eventos ya en memoria (sin fichero): mismas reglas, mismos
/// avisos. Un texto vacío o ilegible da una señal NotConfigured o Inactive con avisos, como el fichero. Lo usa el simulador.
std::unique_ptr<MountSignal> make_scripted_mount_from_text(std::string_view events,
                                                           std::shared_ptr<Clock> clock = nullptr) noexcept;
MessageMount                 make_message_mount(SignalParams params, std::shared_ptr<Clock> clock = nullptr) noexcept;

std::unique_ptr<LaserFiring> make_unconfigured_laser() noexcept;
ManualLaser                  make_manual_laser() noexcept;
std::unique_ptr<LaserFiring> make_scripted_laser(std::filesystem::path events,
                                                 std::shared_ptr<Clock> clock = nullptr) noexcept;
MessageLaser                 make_message_laser(SignalParams params, std::shared_ptr<Clock> clock = nullptr) noexcept;

}   // namespace degoras::mount_signal
