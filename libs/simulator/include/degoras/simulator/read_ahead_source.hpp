/// @file read_ahead_source.hpp
/// Lectura anticipada con K réplicas de la fuente y buffer de reordenación (simulador.md §4.3, [Decidido, 26/12/2026]).
///
/// Por qué existe: decodificar un PNG de la RASA cuesta ≈ 310 ms y su periodo es 285 ms (docs/experimentos/
/// 2026-12-26_lectura_png_tamano_real.md), así que un solo hilo de lectura no llega. Aquí K hilos decodifican K
/// fotogramas distintos a la vez y `read()` los entrega en orden. No cambia la interfaz de `FrameSource`: sigue habiendo un
/// solo consumidor y se entrega lo mismo y en el mismo orden que la fuente sin envolver.

#pragma once

// C++ INCLUDES
#include <atomic>        // std::atomic
#include <cstddef>       // std::size_t
#include <cstdint>       // enteros de tamaño fijo
#include <functional>    // std::function
#include <memory>        // std::unique_ptr, std::shared_ptr

// PROJECT INCLUDES
#include "frame_source/frame_source.hpp"

// NAMESPACES
namespace degoras::simulator
{

/// Ajustes de la lectura anticipada.
struct ReadAheadConfig
{
    /// Número K de réplicas (hilos decodificando a la vez). 0 = automático: al abrir se mide la decodificación de unos
    /// pocos fotogramas y K = ceil(tiempo / periodo) + 1, acotado por `max_workers` [Decidido, 26/12/2026]. Distinto de
    /// 0: se fuerza ese valor (sin medir y sin el tope).
    std::size_t workers = 0;
    /// Tope del K automático [Decidido, 26/12/2026: configurable, por defecto 4].
    std::size_t max_workers = 4;
    /// Fotogramas decodificados que pueden esperar a ser consumidos, además de los K en curso. Acota la memoria:
    /// como mucho K + depth fotogramas decodificados a la vez. SUPUESTO: 2.
    std::size_t depth = 2;
    /// Fotogramas que se leen para medir el tiempo de decodificación del K automático. El primero se descarta
    /// (calentamiento de la caché de ficheros) y se toma la mediana de los demás. SUPUESTO: 3.
    std::size_t probe_frames = 3;
    /// Reloj de la medida del K automático. nullptr = reloj real (steady_clock). Los tests inyectan uno controlado.
    std::shared_ptr<frame_source::Clock> clock;
};

/// Lo que ha decidido el último `open()`: lo consulta la interfaz (CLI, GUI) aunque la fuente esté dentro de otras.
struct ReadAheadInfo
{
    std::atomic<std::size_t> workers{0};     // K en uso (0 = sin abrir)
    std::atomic<double> probe_ms{0.0};       // mediana medida; 0 si no se midió (K forzado o fuente sin salto)
    std::atomic<bool> automatic{false};      // true si K salió de la medida
};

/// Decorador de `FrameSource` con lectura anticipada.
///
/// Cada réplica es una fuente propia (la crea `make_replica`), abierta por separado. La réplica j solo lee los índices
/// i ≡ j (mod K): salta con `skip_to` hasta el suyo y lee. Un buffer de reordenación acotado entrega por orden de índice.
/// `Corrupt` por hueco o por PNG ilegible llega con su `index`, sin atascar a los demás.
///
/// Requisito sobre la fuente interior: que ofrezca `skip_to` (`skipper() != nullptr`). Si no, hay una sola réplica
/// (K = 1) y `skip_to` de este decorador no está disponible.
///
/// GARANTÍAS: nada lanza hacia fuera. `request_stop()` despierta las esperas de `read()` y de los hilos; `close()` y el
/// destructor paran y hacen `join` de todos los hilos, sin `detach`. `delivered` y `corrupt` de `stats()` cuentan lo
/// entregado (no lo anticipado); `dropped` es siempre 0.
class ReadAheadSource final : public frame_source::FrameSource, public frame_source::SkippableFrameSource
{
public:
    using Factory = std::function<std::unique_ptr<frame_source::FrameSource>()>;

    explicit ReadAheadSource(Factory make_replica, ReadAheadConfig config = {});
    ~ReadAheadSource() override;
    ReadAheadSource(const ReadAheadSource&) = delete;
    ReadAheadSource& operator=(const ReadAheadSource&) = delete;

    /// Abre una réplica de prueba, decide K, abre las K réplicas, lanza los hilos y espera a tener K fotogramas listos
    /// (o el fin de la serie): así el primer `read()` no paga la decodificación y `PacedSource` ancla su reloj con la
    /// serie ya en marcha (SUPUESTO: el arranque cuesta una decodificación, ≈ 0,3 s con la RASA).
    /// Un `open()` posterior reutiliza el K medido la primera vez (no se vuelve a medir).
    frame_source::OpenResult open() noexcept override;
    void close() noexcept override;
    std::shared_ptr<const frame_source::SeriesInfo> series_info() const noexcept override;
    frame_source::ReadResult read(std::chrono::milliseconds timeout) noexcept override;
    void request_stop() noexcept override;
    bool is_live() const noexcept override { return false; }
    frame_source::SourceStats stats() const noexcept override;
    frame_source::SkippableFrameSource* skipper() noexcept override;

    /// Solo hacia delante. Vacía lo anticipado que ya no vale y recoloca las réplicas.
    bool skip_to(std::uint64_t index) noexcept override;

    /// K elegido, tiempo medido y si fue automático. Se puede conservar aunque la fuente se destruya.
    std::shared_ptr<const ReadAheadInfo> info() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}   // namespace degoras::simulator
