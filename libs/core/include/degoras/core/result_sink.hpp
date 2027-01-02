/// @file result_sink.hpp
/// Sumideros de resultados (arquitectura.md §6.2): lo que recibe cada `FrameOutput` del hilo de procesado. `core` no
/// conoce Qt: la GUI implementa su propio aviso encima de `LatestSink` (señal en cola, solo en `apps/gui`).

#pragma once

// C++ INCLUDES
#include <atomic>               // std::atomic
#include <chrono>               // std::chrono::milliseconds
#include <condition_variable>   // std::condition_variable
#include <cstdint>              // std::uint64_t
#include <functional>           // std::function
#include <memory>               // std::shared_ptr
#include <mutex>                // std::mutex
#include <vector>               // std::vector

// PROJECT INCLUDES
#include "degoras/result/frame_result.hpp"
#include "frame_source/frame_source.hpp"

// NAMESPACES
namespace degoras::core
{

/// Lo que se entrega por fotograma: el fotograma (nulo si no hubo imagen: `Corrupt`, `Timeout`, fin de serie) y su
/// resultado (arquitectura.md §6.2). El fotograma va como `shared_ptr<const Frame>`: no se copian píxeles. `FrameResult`
/// no lleva imagen.
struct FrameOutput
{
    std::shared_ptr<const frame_source::Frame> frame;
    result::FrameResult result;
};

/// Interfaz del sumidero. Se llama SIEMPRE desde el hilo de procesado, una vez por fotograma y en orden.
///
/// SUPUESTO: arquitectura.md §6.2 la declara como `std::function<void(shared_ptr<const FrameOutput>)>`; aquí es una
/// interfaz (más fácil de probar y de guardar estado) y `CallbackSink` envuelve una función. `push` NO es `noexcept`: la
/// implementa la GUI o la CLI, que pueden lanzar. Una excepción deja la sesión en `Failed` con aviso (arquitectura.md
/// §7), nunca cierra el proceso. Debe volver rápido: un sumidero lento frena el procesado (por eso existe `LatestSink`).
class ResultSink
{
public:
    virtual ~ResultSink() = default;
    virtual void push(std::shared_ptr<const FrameOutput> output) = 0;
};

/// Envuelve una función como sumidero (la forma de arquitectura.md §6.2).
class CallbackSink final : public ResultSink
{
public:
    explicit CallbackSink(std::function<void(std::shared_ptr<const FrameOutput>)> callback) : callback_(std::move(callback)) {}
    void push(std::shared_ptr<const FrameOutput> output) override
    {
        if (callback_) callback_(std::move(output));
    }

private:
    std::function<void(std::shared_ptr<const FrameOutput>)> callback_;
};

/// Política «último gana» para la GUI (arquitectura.md §6.2): una ranura única protegida por un mutex. `push` solo
/// sustituye el contenido de la ranura (sección crítica de unos nanosegundos): nunca espera al consumidor. Si el
/// consumidor no llegó a tomar el anterior, se descarta, y solo se descarta **la presentación**, nunca el procesado.
/// Seguro entre hilos.
class LatestSink final : public ResultSink
{
public:
    /// `notify` (opcional) se llama tras cada `push`, en el hilo de procesado y fuera del mutex; la GUI lo usa para
    /// encolar una señal de Qt. Debe ser rápido y no lanzar (si lanza, se ignora).
    explicit LatestSink(std::function<void()> notify = nullptr) : notify_(std::move(notify)) {}

    void push(std::shared_ptr<const FrameOutput> output) override;

    /// Toma lo último que haya y lo marca como entregado; nulo si no hay nada nuevo desde la última llamada.
    std::shared_ptr<const FrameOutput> take();

    /// Mira lo último sin marcarlo como entregado (nulo si nunca llegó nada).
    std::shared_ptr<const FrameOutput> latest() const;

    /// Espera a que haya algo nuevo (hasta `timeout`) y lo toma; nulo si venció el plazo.
    std::shared_ptr<const FrameOutput> wait_take(std::chrono::milliseconds timeout);

    std::uint64_t pushed() const { return pushed_.load(); }            // resultados recibidos
    std::uint64_t overwritten() const { return overwritten_.load(); }  // resultados que el consumidor no llegó a tomar

private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::shared_ptr<const FrameOutput> slot_;
    bool fresh_ = false;                        // hay algo que el consumidor no ha tomado
    std::function<void()> notify_;
    std::atomic<std::uint64_t> pushed_{0};
    std::atomic<std::uint64_t> overwritten_{0};
};

/// Lo guarda todo, en orden: para la CLI (que lo vuelca a CSV o JSON) y para los tests. Seguro entre hilos.
class CollectingSink final : public ResultSink
{
public:
    void push(std::shared_ptr<const FrameOutput> output) override;

    std::size_t size() const;
    /// Copia de lo recibido hasta ahora (los `FrameOutput` se comparten, no se copian).
    std::vector<std::shared_ptr<const FrameOutput>> snapshot() const;

private:
    mutable std::mutex mutex_;
    std::vector<std::shared_ptr<const FrameOutput>> items_;
};

}   // namespace degoras::core
