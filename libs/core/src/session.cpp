/// @file session.cpp
/// Bucle de procesado en su hilo (arquitectura.md §6.3 y §7). Lo que los contratos no fijan va como SUPUESTO.

// C++ INCLUDES
#include <algorithm>    // std::max
#include <exception>    // std::exception
#include <utility>      // std::exchange

// PROJECT INCLUDES
#include "degoras/core/session.hpp"

// NAMESPACES
namespace degoras::core
{

Session::Session(PipelineConfig config, std::shared_ptr<ResultSink> sink) noexcept
    : pipeline_(std::move(config)), sink_(std::move(sink))
{
}

Session::~Session()
{
    request_stop();
    join();
}

bool Session::start() noexcept
{
    bool expected = false;
    if (!started_.compare_exchange_strong(expected, true)) return false;
    try
    {
        thread_ = std::thread([this] { run(); });
        return true;
    }
    catch (const std::exception& e)
    {
        // No se pudo crear el hilo (recursos del sistema): sesión Failed, sin excepción hacia fuera.
        record_failure(std::string("no se pudo crear el hilo de procesado: ") + e.what());
        mark_finished(tracking::SessionState::Failed);
        return false;
    }
    catch (...)
    {
        record_failure("no se pudo crear el hilo de procesado");
        mark_finished(tracking::SessionState::Failed);
        return false;
    }
}

void Session::request_stop() noexcept
{
    stop_.store(true);
    pipeline_.request_stop();   // despierta un read() bloqueado, también en Realtime (fuente_fotogramas.md §4)
}

bool Session::wait_finished(std::chrono::milliseconds timeout) noexcept
{
    try
    {
        std::unique_lock<std::mutex> lock(mutex_);
        return done_cv_.wait_for(lock, timeout, [this] { return finished_.load(); });
    }
    catch (...)
    {
        return finished_.load();
    }
}

void Session::join() noexcept
{
    try
    {
        std::lock_guard<std::mutex> lock(join_mutex_);
        if (thread_.joinable() && thread_.get_id() != std::this_thread::get_id()) thread_.join();
    }
    catch (...) {}
}

void Session::request_reset(tracking::ResetReason reason) noexcept
{
    try
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_reset_ = reason;
    }
    catch (...) {}
}

void Session::set_bind_options(const calibration::BindOptions& options) noexcept
{
    try
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_bind_ = options;
    }
    catch (...) {}
}

std::string Session::failure() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return failure_;
}

SessionStats Session::stats() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    SessionStats s = stats_;
    if (s.frames > 0)
    {
        s.read_mean_ms = read_sum_ms_ / static_cast<double>(s.frames);
        s.process_mean_ms = process_sum_ms_ / static_cast<double>(s.frames);
    }
    return s;
}

void Session::record_failure(const std::string& message)
{
    try
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (failure_.empty()) failure_ = message;
    }
    catch (...) {}
}

/// Aplica entre fotogramas lo que otro hilo pidió: así `TrackingMachine` y `calibration` solo los toca este hilo.
void Session::drain_commands()
{
    std::optional<tracking::ResetReason> reset;
    std::optional<calibration::BindOptions> bind;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        reset = std::exchange(pending_reset_, std::nullopt);
        bind = std::exchange(pending_bind_, std::nullopt);
    }
    if (bind) pipeline_.set_bind_options(*bind);
    if (reset) pipeline_.request_reset(*reset);
}

void Session::deliver(const std::shared_ptr<const FrameOutput>& out)
{
    if (sink_) sink_->push(out);
}

void Session::run() noexcept
{
    // Barrera (arquitectura.md §7): ninguna excepción sale del hilo; una que escapara de un std::thread llamaría a
    // std::terminate, que es justo el cierre que el requisito prohíbe.
    std::shared_ptr<const FrameOutput> last;
    try
    {
        // La apertura va dentro del hilo para no bloquear a quien llama (una cámara puede tardar). `open()` borra una
        // parada pedida antes (fuente_fotogramas.md §4), así que se vuelve a pedir si ya estaba pedida.
        const frame_source::OpenResult opened = pipeline_.open();
        (void)opened;   // si falla, el primer step() lo publica como Fatal con el motivo en warnings
        if (stop_.load()) pipeline_.request_stop();

        for (;;)
        {
            drain_commands();
            result::FrameResult r = pipeline_.step();
            const Pipeline::StepTiming t = pipeline_.last_timing();
            const bool running = r.session_state == tracking::SessionState::Running;
            state_.store(r.session_state);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                ++stats_.frames;
                read_sum_ms_ += t.read_ms;
                process_sum_ms_ += t.process_ms;
                stats_.read_max_ms = std::max(stats_.read_max_ms, t.read_ms);
                stats_.process_max_ms = std::max(stats_.process_max_ms, t.process_ms);
            }
            last = std::make_shared<const FrameOutput>(FrameOutput{pipeline_.last_frame(), std::move(r)});
            deliver(last);
            if (!running) break;
        }
    }
    catch (const std::exception& e)
    {
        record_failure(std::string("excepción en el hilo de procesado: ") + e.what());
    }
    catch (...)
    {
        record_failure("excepción desconocida en el hilo de procesado");
    }

    // Si algo escapó del paso o del sumidero: sesión Failed con aviso (arquitectura.md §7). Se intenta publicar un
    // último resultado, con el último estado conocido; si el sumidero vuelve a lanzar, se ignora.
    const std::string why = failure();
    if (!why.empty())
    {
        state_.store(tracking::SessionState::Failed);
        try
        {
            FrameOutput out;
            if (last) out = *last;
            out.result.session_state = tracking::SessionState::Failed;
            out.result.input_status = tracking::InputStatus::Failed;
            out.result.transition.reset();
            out.result.warnings.push_back(why);
            deliver(std::make_shared<const FrameOutput>(std::move(out)));
        }
        catch (...) {}
    }
    mark_finished(std::nullopt);
}

/// Marca la sesión como terminada **bajo el mutex** y avisa: así `wait_finished` (que comprueba `finished_` con el mismo
/// mutex) no pierde el aviso entre su comprobación y su espera.
void Session::mark_finished(std::optional<tracking::SessionState> state) noexcept
{
    try
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state) state_.store(*state);
        finished_.store(true);
    }
    catch (...)
    {
        if (state) state_.store(*state);
        finished_.store(true);
    }
    done_cv_.notify_all();
}

}   // namespace degoras::core
