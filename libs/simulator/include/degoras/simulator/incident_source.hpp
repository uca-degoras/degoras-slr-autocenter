/// @file incident_source.hpp
/// Incidencias por índice de fotograma sobre cualquier `FrameSource` (simulador.md §5).
///
/// Todas se aplican **por índice** (no por número de llamada): un fotograma saltado por `PacedSource` no cambia qué
/// incidencia le toca a los demás, y la secuencia es la misma en `Fast` y en `Realtime`.

#pragma once

// C++ INCLUDES
#include <atomic>       // std::atomic
#include <chrono>       // std::chrono::milliseconds
#include <cstdint>      // enteros de tamaño fijo
#include <deque>        // std::deque
#include <functional>   // std::function
#include <map>          // std::map
#include <memory>       // std::unique_ptr, std::shared_ptr
#include <mutex>        // std::mutex
#include <optional>     // std::optional
#include <string>       // std::string
#include <vector>       // std::vector

// PROJECT INCLUDES
#include "frame_source/frame_source.hpp"

// NAMESPACES
namespace degoras::simulator
{

/// Tipos de incidencia (simulador.md §5).
enum class IncidentKind
{
    TargetLost,   // los píxeles de un tramo de otra serie (sin objeto o con el objeto fuera de campo)
    Black,        // imagen de ceros, con el resto del fotograma intacto
    Corrupt,      // ReadStatus::Corrupt con su índice, sin imagen
    Gap,          // `frames` lecturas Corrupt seguidas: faltan fotogramas, como un hueco de numeración (D12)
    Stall         // la cámara tarda `stall` en entregar el fotograma
};

/// Nombre en el fichero de escenario ("target_lost", "black", "corrupt", "gap", "stall").
const char* to_string(IncidentKind kind) noexcept;
/// Inverso de `to_string`; nullopt si el texto no es ninguno.
std::optional<IncidentKind> incident_kind_from_string(const std::string& text) noexcept;

struct Incident
{
    IncidentKind kind = IncidentKind::Corrupt;
    std::uint64_t at = 0;                       // índice de fotograma (posición dentro de la vuelta con --loop)
    std::uint64_t frames = 1;                   // duración en fotogramas (TargetLost, Black, Corrupt, Gap)
    std::chrono::milliseconds stall{0};         // Stall: cuánto tarda la cámara
    std::string segment;                        // TargetLost: nombre del segmento
};

/// Cuántos fotogramas (y paradas) ha tocado cada tipo de incidencia.
struct IncidentStats
{
    std::uint64_t target_lost = 0, black = 0, corrupt = 0, gap = 0, stall = 0;
};

/// Fotograma del segmento para el índice pedido (lo resuelve quien lo crea: módulo la longitud del segmento, etc.).
/// nullptr si no se pudo leer.
using SegmentProvider = std::function<std::shared_ptr<const frame_source::Frame>(std::uint64_t index)>;

/// Inyección en vivo y contadores, seguros entre hilos. Se comparte entre la fuente y quien la controla (GUI).
class IncidentControl
{
public:
    /// Incidencia manual: se aplica a partir del siguiente fotograma que se lea y durante `frames` fotogramas
    /// consecutivos (una sola vez en `Stall`). `at` se ignora. Las manuales tienen prioridad sobre las del escenario.
    void inject(const Incident& incident) noexcept;
    IncidentStats stats() const noexcept;

private:
    friend class IncidentSource;
    bool pop(Incident& out) noexcept;                // lo usa IncidentSource
    void add(IncidentKind kind, std::uint64_t n) noexcept;

    mutable std::mutex m_;
    std::deque<Incident> pending_;
    IncidentStats stats_;
};

struct IncidentConfig
{
    std::vector<Incident> incidents;                     // del escenario, ya sin aleatoriedad
    std::map<std::string, SegmentProvider> segments;     // por nombre, para TargetLost
    /// Longitud de la vuelta con --loop (nullptr o 0 = sin bucle o aún desconocida): las incidencias se aplican sobre
    /// `índice mod longitud` [Decidido, 26/12/2026], mientras el índice entregado sigue creciendo.
    std::shared_ptr<std::atomic<std::uint64_t>> lap_length;
    /// Si no es nulo, se anota aquí la vuelta (índice / longitud de la vuelta) del último fotograma entregado. Con la
    /// lectura anticipada por debajo del bucle, las réplicas van por delante: la vuelta «en curso» la fija quien entrega.
    std::shared_ptr<std::atomic<std::uint64_t>> laps;
    std::shared_ptr<frame_source::Clock> clock;          // para la espera de Stall; nullptr = reloj real
    std::shared_ptr<IncidentControl> control;            // nullptr = se crea uno
};

/// Decorador de `FrameSource`. Precedencia cuando varias incidencias del escenario coinciden en un fotograma
/// (SUPUESTO): Corrupt y Gap, luego TargetLost, luego Black; Stall se suma a cualquiera de ellas.
///
/// Un fotograma con Corrupt o Gap no consulta a la fuente interior; Black y TargetLost sí la leen (necesitan la hora y
/// los ajustes del fotograma) y sustituyen solo los píxeles. La fuente interior se mantiene sincronizada «perezosamente»
/// (`skip_to` si lo ofrece, lectura y descarte si no) la próxima vez que haga falta un fotograma suyo.
class IncidentSource final : public frame_source::FrameSource, public frame_source::SkippableFrameSource
{
public:
    IncidentSource(std::unique_ptr<frame_source::FrameSource> inner, IncidentConfig config);

    frame_source::OpenResult open() noexcept override;
    void close() noexcept override;
    std::shared_ptr<const frame_source::SeriesInfo> series_info() const noexcept override;
    frame_source::ReadResult read(std::chrono::milliseconds timeout) noexcept override;
    void request_stop() noexcept override;
    bool is_live() const noexcept override;
    frame_source::SourceStats stats() const noexcept override;
    frame_source::SkippableFrameSource* skipper() noexcept override { return this; }

    /// Solo hacia delante. No toca la fuente interior hasta la siguiente lectura.
    bool skip_to(std::uint64_t index) noexcept override;

    std::shared_ptr<IncidentControl> control() const noexcept { return control_; }

private:
    /// Incidencia del escenario que toca al fotograma `n` (posición `pos` dentro de la vuelta), si hay.
    struct Plan
    {
        std::optional<Incident> lost_data;     // Corrupt o Gap (sin imagen)
        std::optional<Incident> pixels;        // TargetLost o Black
        std::optional<std::chrono::milliseconds> stall;
    };
    Plan plan_for(std::uint64_t n);
    bool wait_stall(std::chrono::milliseconds d) noexcept;
    /// Deja la fuente interior lista para entregar el fotograma `n`. Devuelve un resultado si el fin o un fallo llegan
    /// antes (se entrega tal cual).
    std::optional<frame_source::ReadResult> sync_inner(std::uint64_t n, std::chrono::milliseconds timeout);
    frame_source::ReadResult read_impl(std::chrono::milliseconds timeout);

    std::unique_ptr<frame_source::FrameSource> inner_;
    IncidentConfig cfg_;
    std::shared_ptr<IncidentControl> control_;
    std::shared_ptr<frame_source::Clock> clock_;
    // `opened_` y lo que sigue hasta `simulated_corrupt_` son del hilo consumidor (el que llama a open(), read(), skip_to()
    // y close()): fuente_fotogramas.md §4 admite un solo consumidor, y solo `request_stop()` es seguro desde otro hilo.
    bool opened_ = false;
    std::atomic<bool> stop_{false};
    std::uint64_t next_index_ = 0;              // índice del siguiente fotograma a entregar
    std::uint64_t inner_pos_ = 0;               // siguiente índice de la fuente interior
    Incident manual_;                            // incidencia manual en curso
    std::uint64_t manual_left_ = 0;
    std::vector<std::uint64_t> stall_lap_;      // por incidencia Stall: vuelta (+1) en la que ya se aplicó
    /// Lecturas Corrupt inventadas (se suman a stats().corrupt). Atómico porque `stats()` puede llamarse desde otro hilo
    /// (la GUI muestra los contadores mientras el consumidor lee).
    std::atomic<std::uint64_t> simulated_corrupt_{0};
};

}   // namespace degoras::simulator
