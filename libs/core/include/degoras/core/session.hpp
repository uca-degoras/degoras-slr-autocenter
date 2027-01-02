/// @file session.hpp
/// Sesión: el bucle de procesado en su propio hilo (arquitectura.md §4 y §6). Llama a `Pipeline::step` hasta el fin de la
/// serie, un fallo fatal o `request_stop()`, y entrega cada `FrameOutput` a un `ResultSink`. Sin Qt.

#pragma once

// C++ INCLUDES
#include <atomic>               // std::atomic
#include <chrono>               // std::chrono::milliseconds
#include <condition_variable>   // std::condition_variable
#include <memory>               // std::shared_ptr
#include <mutex>                // std::mutex
#include <optional>             // std::optional
#include <string>               // std::string
#include <thread>               // std::thread

// PROJECT INCLUDES
#include "degoras/core/pipeline.hpp"
#include "degoras/core/result_sink.hpp"

// NAMESPACES
namespace degoras::core
{

/// Tiempos acumulados por fotograma, en milisegundos (medida de la issue 18; arquitectura.md §6.5).
struct SessionStats
{
    std::uint64_t frames = 0;           // pasos dados
    double read_mean_ms = 0.0;          // dentro de `source.read()`, esperas incluidas
    double read_max_ms = 0.0;
    double process_mean_ms = 0.0;       // el resto del paso
    double process_max_ms = 0.0;
};

class Session
{
public:
    /// No arranca nada: `start()` lo hace. `sink` puede ser nulo (se descartan los resultados).
    Session(PipelineConfig config, std::shared_ptr<ResultSink> sink) noexcept;

    /// `request_stop()` y `join()`: no se destruye la fuente antes de que el hilo haya terminado (arquitectura.md §6.3).
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    /// Lanza el hilo de procesado. Falso si ya estaba lanzado o si no se pudo crear el hilo (la sesión queda `Failed`).
    /// La apertura de la fuente ocurre dentro del hilo: no bloquea a quien llama.
    bool start() noexcept;

    /// Pide parar. Seguro desde cualquier hilo y repetible. Despierta las esperas de la fuente (también las del ritmo
    /// `Realtime`); el hilo publica un último resultado con `session = Finished` y termina (§6.3).
    void request_stop() noexcept;

    /// Espera hasta `timeout` a que el hilo termine su trabajo, sin hacer `join`. Verdadero si ya terminó. Para que la
    /// interfaz no se bloquee más de lo necesario: se sondea con un plazo corto y, al terminar, `join()` es inmediato.
    bool wait_finished(std::chrono::milliseconds timeout) noexcept;

    /// `join` del hilo. Bloquea hasta que termine; después no se vuelve a llamar al sumidero (§6.3). No usa `detach`.
    void join() noexcept;

    /// Controles desde otro hilo: se encolan y el bucle los aplica entre fotogramas (arquitectura.md §6.2), de modo que
    /// la máquina y la calibración nunca se tocan desde dos hilos.
    void request_reset(tracking::ResetReason reason) noexcept;
    void set_bind_options(const calibration::BindOptions& options) noexcept;

    bool started() const noexcept { return started_.load(); }
    bool finished() const noexcept { return finished_.load(); }

    /// Estado de la sesión del último resultado entregado (`Running` hasta que termine).
    tracking::SessionState state() const noexcept { return state_.load(); }

    /// Motivo del fallo si la sesión acabó en `Failed` por una excepción (vacío en otro caso).
    std::string failure() const;

    SessionStats stats() const;

private:
    void run() noexcept;
    void deliver(const std::shared_ptr<const FrameOutput>& out);
    void drain_commands();
    void record_failure(const std::string& message);
    void mark_finished(std::optional<tracking::SessionState> state) noexcept;

    Pipeline pipeline_;
    std::shared_ptr<ResultSink> sink_;
    std::thread thread_;
    std::mutex join_mutex_;

    std::atomic<bool> started_{false};
    std::atomic<bool> stop_{false};
    std::atomic<bool> finished_{false};
    std::atomic<tracking::SessionState> state_{tracking::SessionState::Running};

    mutable std::mutex mutex_;                     // protege lo de abajo
    std::condition_variable done_cv_;
    std::optional<tracking::ResetReason> pending_reset_;
    std::optional<calibration::BindOptions> pending_bind_;
    std::string failure_;
    SessionStats stats_;
    double read_sum_ms_ = 0.0;
    double process_sum_ms_ = 0.0;
};

}   // namespace degoras::core
