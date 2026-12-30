/// @file simulator.hpp
/// API del simulador «en vivo» para la CLI (issue 21) y la GUI (issue 22), sin Qt (simulador.md §7).
///
/// `make_simulator` compone la cadena
///   PngSequenceSource ─► [LoopSource] ─► ReadAheadSource ─► IncidentSource ─► PacedSource
/// (el bucle y la fuente PNG se repiten en cada réplica de la lectura anticipada; con la serie precargada no hay
/// réplicas: MemoryFrameSource ─► [LoopSource] ─► IncidentSource ─► PacedSource) y la señal de montura (`make_scripted_mount_from_text` más un control manual). El resultado se mete en
/// `core::PipelineConfig::source` y `::mount`. Ninguna función lanza.

#pragma once

// C++ INCLUDES
#include <cstddef>      // std::size_t
#include <cstdint>      // enteros de tamaño fijo
#include <memory>       // std::unique_ptr, std::shared_ptr
#include <string>       // std::string
#include <vector>       // std::vector

// PROJECT INCLUDES
#include "degoras/mount_signal/mount_signal.hpp"
#include "degoras/simulator/incident_source.hpp"
#include "degoras/simulator/loop_source.hpp"
#include "degoras/simulator/read_ahead_source.hpp"
#include "degoras/simulator/scenario.hpp"
#include "frame_source/frame_source.hpp"

// NAMESPACES
namespace degoras::simulator
{

struct SimulatorOptions
{
    frame_source::PaceMode mode = frame_source::PaceMode::Realtime;
    double speed = 1.0;                // 2.0 = doble velocidad (PacedSource::speed_factor)
    ReadAheadConfig read_ahead{};      // workers = 0: K automático (§4.3); distinto de 0: lo fuerza
    std::size_t max_workers = 4;       // tope de K en automático [Decidido, 26/12/2026: configurable, por defecto 4]
    /// 0 = no precargar (§4.3); si no, la serie entera en memoria hasta ese tamaño. La precarga se lee en orden con una
    /// sola fuente y no usa lectura anticipada (K = 1, sin réplicas); si además se fuerza `read_ahead.workers`, se avisa
    /// en `warnings` y se ignora.
    std::size_t preload_max_mb = 0;
    /// Umbral del aviso de la precarga: si (fotogramas × decodificación medida de los primeros) pasa de este tiempo, se
    /// avisa en `warnings`. [Decidido, 26/12/2026] 5 s (el arranque aceptable es de 4–5 s, contexto §5).
    std::int64_t preload_warn_ms = 5000;
    bool loop = false;                 // --loop (§6), desactivado por defecto [Decidido, 26/12/2026]
    /// Reloj de PacedSource y de la espera de las paradas. nullptr = reloj real. SUPUESTO: se añade para que los tests
    /// controlen el tiempo; el diseño no lo menciona.
    std::shared_ptr<frame_source::Clock> clock;
};

/// Contadores del simulador.
struct SimulatorStats
{
    IncidentStats incidents;
    std::size_t read_ahead_workers = 0;     // K en uso (0 = sin abrir, o con la serie precargada sin abrir aún)
    double read_ahead_probe_ms = 0.0;       // decodificación medida para el K automático (0 = no se midió)
    std::uint64_t laps = 0;                 // vueltas completadas con --loop
};

/// Lo que usa la interfaz para tocar el simulador en vivo. Seguro desde cualquier hilo.
class SimulatorControl
{
public:
    virtual ~SimulatorControl() = default;
    /// Incidencia manual: se aplica a partir del siguiente fotograma que se lea (botones de la GUI). No es reproducible.
    virtual void inject(const Incident& incident) noexcept = 0;
    /// Pone la señal de montura a mano (delega en `ManualControl` de mount_signal). Desde la primera llamada manda sobre
    /// los eventos del escenario.
    virtual void set_mount_active(bool active) noexcept = 0;
    virtual SimulatorStats stats() const noexcept = 0;
};

struct SimulatorSetup
{
    std::unique_ptr<frame_source::FrameSource> source;   // → PipelineConfig::source. Nulo si algo falló (ver `warnings`)
    std::unique_ptr<mount_signal::MountSignal> mount;    // → PipelineConfig::mount
    std::shared_ptr<SimulatorControl> control;
    std::vector<Incident> resolved;                      // lista final, ya sin aleatoriedad (simulador.md §5)
    std::vector<std::string> warnings;                   // y los motivos si `source` es nulo
};

/// Compone el simulador. Un escenario o una serie inválidos no lanzan: `source` queda nulo y `warnings` dice por qué
/// (SUPUESTO de simulador.md §7: aquí se prefiere fallar claro a un valor por defecto sin sentido).
/// SUPUESTO: el número de fotogramas de la serie, para expandir el escenario aleatorio, es el de ficheros .PNG de la
/// carpeta (numeración contigua desde el primero).
SimulatorSetup make_simulator(const Scenario& scenario, const SimulatorOptions& options = {}) noexcept;

}   // namespace degoras::simulator
