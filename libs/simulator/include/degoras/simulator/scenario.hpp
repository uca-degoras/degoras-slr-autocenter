/// @file scenario.hpp
/// Escenario del simulador: qué serie se reproduce y qué incidencias se inyectan (simulador.md §6). Formato JSON
/// versionado. Ninguna función lanza: los errores se devuelven como datos, todos a la vez (como la carga de calibration).

#pragma once

// C++ INCLUDES
#include <chrono>        // std::chrono::milliseconds
#include <cstdint>       // enteros de tamaño fijo
#include <filesystem>    // std::filesystem::path
#include <optional>      // std::optional
#include <string>        // std::string
#include <string_view>   // std::string_view
#include <vector>        // std::vector

// PROJECT INCLUDES
#include "degoras/simulator/incident_source.hpp"

// NAMESPACES
namespace degoras::simulator
{

/// Única versión del formato que se acepta.
constexpr int kScenarioVersion = 1;

/// Un problema del escenario: dónde (ruta dentro del JSON) y qué.
struct ScenarioIssue
{
    std::string where;
    std::string message;
};

/// Serie alternativa del mismo tamaño y cámara que la principal (tramos de blanco perdido).
struct ScenarioSegment
{
    std::string name;
    std::string series;   // carpeta de PNG
};

/// Evento de la señal de montura, por índice de fotograma (senales_externas.md §6b).
struct ScenarioMountEvent
{
    std::uint64_t at = 0;
    std::string value;    // "active", "inactive", "link_down" o "link_up"
};

/// Incidencias aleatorias: probabilidad por fotograma de cada tipo (un solo sorteo por fotograma).
struct ScenarioRandom
{
    double corrupt_prob = 0.0;
    double black_prob = 0.0;
};

struct Scenario
{
    std::string series;                                  // carpeta de PNG de la serie principal
    std::optional<std::string> camera_id;                // si falta, la fuente lo deduce del .txt o del tamaño
    /// Periodo de la serie: si se da, manda siempre. Si falta, `make_simulator` usa la mediana de las diferencias entre las
    /// horas de la serie (≥ 3 fotogramas válidos) y, si tampoco, `default_frame_period(camera_id)`.
    std::optional<std::chrono::milliseconds> frame_period;
    std::uint64_t seed = 0;                              // semilla del escenario aleatorio (no del contenido de las imágenes)
    std::vector<ScenarioSegment> segments;
    std::vector<Incident> incidents;
    std::vector<ScenarioMountEvent> mount;
    std::optional<ScenarioRandom> random;
};

struct ScenarioLoad
{
    std::optional<Scenario> scenario;        // vacío si hay errores
    std::vector<ScenarioIssue> errors;
    std::vector<ScenarioIssue> warnings;
};

/// Lee y valida un escenario. Con cualquier error, `scenario` queda vacío y `errors` los lleva todos.
/// Las rutas relativas del escenario (`series` y las de los segmentos) se toman respecto a la carpeta del fichero de
/// escenario [Propuesta]; las absolutas se dejan tal cual. Así el escenario funciona igual se lance desde donde se lance.
ScenarioLoad load_scenario(const std::filesystem::path& file) noexcept;
/// Lo mismo desde el texto JSON (lo usan los tests y quien lo lleve ya en memoria). `base_dir`: carpeta respecto a la que
/// se resuelven las rutas relativas; vacía = se dejan como están (respecto al directorio de trabajo).
ScenarioLoad parse_scenario(std::string_view json_text, const std::filesystem::path& base_dir = {}) noexcept;

/// Lista explícita de incidencias: las del escenario más las aleatorias, expandidas con SplitMix64 y la semilla del
/// escenario para los fotogramas 0 … frame_count − 1 (un sorteo por fotograma: corrupt_prob, luego black_prob), ordenadas
/// por índice. La misma semilla y el mismo número de fotogramas dan siempre la misma lista, en cualquier toolchain.
std::vector<Incident> expand_incidents(const Scenario& scenario, std::uint64_t frame_count) noexcept;

/// Texto de eventos de montura por índice (senales_externas.md §6b: «mount, frame:60, active»), listo para
/// `make_scripted_mount_from_text`. Vacío si el escenario no tiene eventos de montura.
std::string mount_events_text(const Scenario& scenario);

/// Periodo por omisión de una cámara; nullopt si no se conoce. Es la ÚNICA tabla de periodos por `camera_id` del simulador.
/// SUPUESTO, pendiente de confirmar con el ROA: ASI585MC (SFEL) 240 ms y ASI2600MM (RASA) 285 ms (cifras del plan, issue 23).
/// Es el último recurso de `make_simulator`, tras `frame_period_ms` y las horas de la serie.
std::optional<std::chrono::milliseconds> default_frame_period(const std::string& camera_id) noexcept;

}   // namespace degoras::simulator
