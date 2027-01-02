// Señal «por mensajes» (senales_externas.md §6c): nivel con latido, historial, asociación a fotogramas (§3.4) y
// detección del corte con reloj monótono inyectable (§3.3). Segura entre hilos: push() puede venir del transporte.

// C++ INCLUDES
#include <algorithm>
#include <mutex>

// PROJECT INCLUDES
#include "signal_core.hpp"

// NAMESPACES
namespace degoras::mount_signal::detail
{

namespace
{

using SysTime = std::chrono::system_clock::time_point;
using SteadyTime = std::chrono::steady_clock::time_point;

class MessageCore final : public SignalCore, public MessageSink
{
public:
    MessageCore(SignalId id, SignalParams params, std::shared_ptr<Clock> clock) : id_(id), params_(params), clock_(std::move(clock))
    {
        // SUPUESTO: un parámetro no positivo no tiene sentido (el corte saltaría siempre o el historial no guardaría
        // nada): se usa el valor por defecto y se avisa.
        const SignalParams defaults;
        // Techo de 24 h (SUPUESTO) antes de convertir a nanosegundos: un valor enorme desbordaría la conversión y las
        // comparaciones con el reloj. Es el mismo techo que la incertidumbre de un fotograma (clamp_uncertainty).
        constexpr std::chrono::milliseconds kCeiling = std::chrono::hours(24);
        if (params_.link_timeout > kCeiling)
            params_.link_timeout = kCeiling, warn("link_timeout mayor de 24 h: se acota a 24 h");
        if (params_.history > kCeiling)
            params_.history = kCeiling, warn("history mayor de 24 h: se acota a 24 h");
        if (params_.max_delay > kCeiling)
            params_.max_delay = kCeiling, warn("max_delay mayor de 24 h: se acota a 24 h");
        if (params_.link_timeout <= std::chrono::milliseconds::zero())
            params_.link_timeout = defaults.link_timeout, warn("link_timeout no positivo: se usa el valor por defecto");
        if (params_.history <= std::chrono::milliseconds::zero())
            params_.history = defaults.history, warn("history no positivo: se usa el valor por defecto");
        if (params_.max_delay < std::chrono::milliseconds::zero())
            params_.max_delay = defaults.max_delay, warn("max_delay negativo: se usa el valor por defecto");
        config_warnings_ = log_.all();   // sobreviven a reset(), como en ScriptCore y UnconfiguredCore
        ref_ = clock_->now();
    }

    void push(const SignalMessage& msg) noexcept override
    {
        try
        {
            std::lock_guard<std::mutex> lock(mutex_);
            apply(msg);
        }
        catch (...)
        {
            // Nada escapa. El mensaje se pierde, la señal sigue.
        }
    }

    void push_malformed() noexcept override
    {
        try
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ++stats_.discarded;   // no cuenta como llegada para el corte (§3.6)
        }
        catch (...)
        {
        }
    }

    RawReading read(const frame_source::FrameTime& time, std::uint64_t) noexcept override
    {
        try
        {
            std::lock_guard<std::mutex> lock(mutex_);
            // Corte: tiempo desde la llegada del último mensaje válido. SUPUESTO: antes del primer mensaje, desde la
            // creación o el último reset (así una señal que nunca conecta acaba marcada como cortada).
            if (clock_->now() - ref_ > params_.link_timeout)
                return {true, false, true};   // Inactive + link_lost (estados.md §6.2, fila 21)
            if (!has_msg_)
                return {true, false, false};  // sin mensajes aún: Inactive (§3.4 regla 1)
            if (time.quality != frame_source::TimeQuality::Unknown && time.utc && utc_in_range(*time.utc))
                return {true, active_in_window(*time.utc, time.uncertainty), false};
            return {true, last_value_, false};   // regla 3: sin hora, el último valor
        }
        catch (...)
        {
            return {};
        }
    }

    void reset() noexcept override
    {
        try
        {
            std::lock_guard<std::mutex> lock(mutex_);
            history_.clear();
            has_msg_ = false;
            last_value_ = false;
            stats_ = {};
            log_.clear();
            for (const std::string& w : config_warnings_)
                log_.add(w);   // los avisos de configuración no se borran: la configuración sigue siendo la misma
            ref_ = clock_->now();
        }
        catch (...)
        {
        }
    }

    SignalStats stats() const noexcept override
    {
        try
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return stats_;
        }
        catch (...)
        {
            return {};
        }
    }

    std::vector<std::string> warnings() const noexcept override
    {
        try
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return log_.all();
        }
        catch (...)
        {
            return {};
        }
    }

private:
    struct Entry
    {
        SysTime t;
        bool active;
    };

    void warn(std::string text) noexcept { log_.add(std::move(text)); }

    void apply(const SignalMessage& m)
    {
        if (m.signal != id_ || !utc_in_range(m.utc))
        {
            ++stats_.discarded;   // señal ajena u hora imposible: se trata como mal formado, no es llegada (§3.6)
            return;
        }
        // Mensaje bien formado: el enlace está vivo aunque luego se descarte por orden.
        // SUPUESTO: un duplicado o un mensaje fuera de orden cuenta como llegada (es un mensaje válido, §3.3).
        ref_ = clock_->now();

        if (has_msg_)
        {
            if (m.seq == last_seq_)
            {
                ++stats_.duplicated;
                ++stats_.discarded;
                return;
            }
            if (m.seq < last_seq_)
            {
                // Reinicio del emisor (§3.6, [Propuesta]): seq retrocede pero la hora avanza. Se acepta, sin contar hueco.
                if (m.utc <= last_utc_)
                {
                    ++stats_.out_of_order;
                    ++stats_.discarded;
                    return;
                }
            }
            else if (m.utc < last_utc_)   // regla 6: hora anterior a la ya aplicada
            {
                ++stats_.out_of_order;
                ++stats_.discarded;
                return;
            }
            else
                stats_.gaps += m.seq - last_seq_ - 1;
        }

        ++stats_.received;
        // Regla 7: se aplica igual, pero se cuenta y se avisa si llegó con más retraso que max_delay.
        if (clock_->utc_now() - m.utc > params_.max_delay)
        {
            ++stats_.late;
            warn("mensaje tardío (seq " + std::to_string(m.seq) + ")");
        }
        // Historial: solo los cambios (regla 5). A igual hora gana el último mensaje.
        if (!history_.empty() && history_.back().t == m.utc)
            history_.back().active = m.active;
        else if (history_.empty() || history_.back().active != m.active)
            history_.push_back({m.utc, m.active});
        // Se descarta lo anterior a history, conservando la última entrada anterior al corte (da el estado en él).
        const SysTime cutoff = m.utc - std::chrono::duration_cast<SysTime::duration>(params_.history);
        while (history_.size() >= 2 && history_[1].t <= cutoff)
            history_.erase(history_.begin());
        has_msg_ = true;
        last_seq_ = m.seq;
        last_utc_ = m.utc;
        last_value_ = m.active;
    }

    /// Reglas 1 y 2 de §3.4: Active si el estado fue Active en algún instante de [utc − u, utc + u].
    bool active_in_window(SysTime utc, std::chrono::nanoseconds uncertainty) const
    {
        // Redondeo conservador: la ventana nunca se estrecha. El borde inferior es utc − u, y el redondeo hacia abajo
        // de ese borde equivale a restar ceil(u); el superior es utc + u redondeado hacia arriba, también con ceil(u).
        // (duration_cast truncaría hacia cero y, con un reloj de 100 ns, dejaría fuera hasta 99 ns de ventana.)
        const auto u = std::chrono::ceil<SysTime::duration>(clamp_uncertainty(uncertainty));
        const SysTime lo = utc - u, hi = utc + u;
        bool at_lo = false;   // sin mensajes anteriores: Inactive
        for (const Entry& e : history_)
        {
            if (e.t <= lo)
                at_lo = e.active;
            else if (e.t <= hi && e.active)
                return true;
        }
        return at_lo;
    }

    SignalId id_;
    SignalParams params_;
    std::shared_ptr<Clock> clock_;
    mutable std::mutex mutex_;
    std::vector<Entry> history_;
    bool has_msg_ = false;
    bool last_value_ = false;
    std::uint64_t last_seq_ = 0;
    SysTime last_utc_{};
    SteadyTime ref_{};
    SignalStats stats_;
    WarningLog log_;
    std::vector<std::string> config_warnings_;
};

}   // namespace

std::shared_ptr<SignalCore> make_message_core(SignalId id, SignalParams params, std::shared_ptr<Clock> clock,
                                              std::shared_ptr<MessageSink>& sink) noexcept
{
    try
    {
        // Sin reloj (solo si no hubo memoria para el reloj por defecto) no se puede medir el corte: la señal queda sin
        // configurar, con aviso, y no se desreferencia nada.
        if (!clock)
            return make_unconfigured_core({"no hay reloj para la señal por mensajes: queda sin configurar"});
        auto core = std::make_shared<MessageCore>(id, params, std::move(clock));
        sink = core;
        return core;
    }
    catch (...)
    {
        return nullptr;
    }
}

}   // namespace degoras::mount_signal::detail
