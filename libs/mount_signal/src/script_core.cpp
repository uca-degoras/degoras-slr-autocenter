// Señal «por guion» (senales_externas.md §6b): eventos de un fichero de texto, por hora UTC o por índice de
// fotograma, con link_down / link_up para simular cortes. Es una función pura de (hora, índice): dos ejecuciones dan
// lo mismo.

// C++ INCLUDES
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <istream>
#include <mutex>
#include <sstream>
#include <string_view>

// PROJECT INCLUDES
#include "signal_core.hpp"

// NAMESPACES
namespace degoras::mount_signal::detail
{

namespace
{

enum class Kind { Active, Inactive, LinkDown, LinkUp };

struct Event
{
    std::int64_t pos;   // nanosegundos desde 1970 (modo UTC) o índice de fotograma (modo índice)
    Kind kind;
};

std::string trim(const std::string& s)
{
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos)
        return {};
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

std::int64_t to_ns(std::chrono::system_clock::time_point t) noexcept
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
}

class ScriptCore final : public SignalCore
{
public:
    ScriptCore(std::vector<Event> events, bool by_frame, std::vector<std::string> warnings)
        : events_(std::move(events)), by_frame_(by_frame)
    {
        for (auto& w : warnings)
            log_.add(std::move(w));
    }

    RawReading read(const frame_source::FrameTime& time, std::uint64_t index) noexcept override
    {
        try
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (by_frame_)
                // Se acota antes de convertir: un índice mayor que INT64_MAX daría un valor negativo (conversión sin
                // definir antes de C++20 y sin sentido aquí).
                return evaluate(static_cast<std::int64_t>(std::min<std::uint64_t>(index, INT64_MAX)), 0);
            if (time.quality == frame_source::TimeQuality::Unknown || !time.utc || !utc_in_range(*time.utc))
                return last_;   // SUPUESTO: fotograma sin hora en un guion por hora: repite la lectura anterior
            const std::int64_t u = clamp_uncertainty(time.uncertainty).count();
            last_ = evaluate(to_ns(*time.utc), u);
            return last_;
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
            last_ = {true, false, false};
        }
        catch (...)
        {
        }
    }

    SignalStats stats() const noexcept override { return {}; }
    std::vector<std::string> warnings() const noexcept override { return log_.all(); }

private:
    /// Reglas de §3.4 sobre los eventos: Active si lo fue en algún instante de [t − u, t + u]. En modo índice u = 0.
    RawReading evaluate(std::int64_t t, std::int64_t u) const
    {
        const std::int64_t lo = t - u, hi = t + u;
        bool at_lo = false, any_in = false, link_down = false;
        std::int64_t down_at = 0;
        for (const Event& e : events_)
        {
            if (e.kind == Kind::Active || e.kind == Kind::Inactive)
            {
                if (e.pos <= lo)
                    at_lo = e.kind == Kind::Active;
                else if (e.pos <= hi && e.kind == Kind::Active)
                    any_in = true;
            }
            else if (e.pos <= t)   // el enlace se evalúa en la hora del fotograma, no en la ventana
            {
                // El instante del corte es el de la TRANSICIÓN a link_down: dos link_down seguidos sin link_up no lo
                // reinician (si no, un corte largo parecería siempre recién empezado y no superaría el timeout).
                if (e.kind == Kind::LinkDown)
                {
                    if (!link_down)
                        down_at = e.pos;
                    link_down = true;
                }
                else
                    link_down = false;
            }
        }
        // Corte: con hora, solo cuenta si dura más que el timeout por defecto (SUPUESTO: 1 s, el de SignalParams);
        // por índice no hay tiempo con que medir, así que el corte es inmediato (SUPUESTO).
        const bool lost = link_down && (by_frame_ || t - down_at > std::chrono::nanoseconds(SignalParams{}.link_timeout).count());
        if (lost)
            return {true, false, true};
        return {true, at_lo || any_in, false};
    }

    std::vector<Event> events_;
    bool by_frame_;
    mutable std::mutex mutex_;
    RawReading last_{true, false, false};
    WarningLog log_;
};

}   // namespace

namespace
{

/// Analiza el guion de un flujo de texto. Lo comparten la versión con fichero y la versión con texto en memoria, para
/// que apliquen exactamente las mismas reglas.
std::shared_ptr<SignalCore> make_script_core_from_stream(SignalId id, std::istream& in) noexcept
{
    try
    {
        const char* mine = id == SignalId::Mount ? "mount" : "laser_firing";
        std::vector<Event> events;
        std::vector<std::string> warnings;
        bool any_utc = false, any_frame = false;
        std::string line;
        std::size_t n = 0;
        while (std::getline(in, line))
        {
            ++n;
            line = trim(line);
            if (line.empty() || line[0] == '#')   // los comentarios son líneas completas (§6)
                continue;
            const std::string where = "línea " + std::to_string(n) + ": ";
            if (line.back() == ',')   // «mount, frame:10, active,»: std::getline no daría un cuarto campo y pasaría por buena
            {
                warnings.push_back(where + "coma final, se ignora");
                continue;
            }
            std::vector<std::string> f;
            std::stringstream ss(line);
            for (std::string part; std::getline(ss, part, ',');)
                f.push_back(trim(part));
            if (f.size() != 3)
            {
                warnings.push_back(where + "mal formada, se ignora");
                continue;
            }
            if (f[0] != "mount" && f[0] != "laser_firing")
            {
                warnings.push_back(where + "señal desconocida '" + f[0] + "', se ignora");
                continue;
            }
            std::int64_t pos = 0;
            bool frame = false;
            if (f[1].rfind("frame:", 0) == 0)
            {
                frame = true;
                const std::string num = f[1].substr(6);
                if (num.empty() || num.size() > 18 || num.find_first_not_of("0123456789") != std::string::npos)
                {
                    warnings.push_back(where + "índice de fotograma ilegible, se ignora");
                    continue;
                }
                pos = std::stoll(num);
            }
            else
            {
                std::chrono::system_clock::time_point tp;
                if (!parse_utc(f[1], tp))
                {
                    warnings.push_back(where + "hora UTC ilegible, se ignora");
                    continue;
                }
                pos = to_ns(tp);
            }
            Kind kind;
            if (f[2] == "active")
                kind = Kind::Active;
            else if (f[2] == "inactive")
                kind = Kind::Inactive;
            else if (f[2] == "link_down")
                kind = Kind::LinkDown;
            else if (f[2] == "link_up")
                kind = Kind::LinkUp;
            else
            {
                warnings.push_back(where + "valor desconocido '" + f[2] + "', se ignora");
                continue;
            }
            (frame ? any_frame : any_utc) = true;
            if (f[0] == mine)
                events.push_back({pos, kind});
        }
        if (any_utc && any_frame)   // §6: se rechaza el fichero entero
            return make_unconfigured_core({"el fichero de eventos mezcla horas UTC e índices de fotograma: se rechaza"});
        if (!std::is_sorted(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.pos < b.pos; }))
        {
            warnings.push_back("eventos no ordenados: se ordenan por hora o índice");
            std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.pos < b.pos; });
        }
        if (events.empty())
            warnings.push_back(std::string("el fichero no tiene eventos de '") + mine + "': la señal queda Inactive");
        return std::make_shared<ScriptCore>(std::move(events), any_frame, std::move(warnings));
    }
    catch (...)
    {
        return make_unconfigured_core({"error interno al leer el fichero de eventos"});
    }
}

}   // namespace

std::shared_ptr<SignalCore> make_script_core(SignalId id, const std::filesystem::path& path) noexcept
{
    try
    {
        std::ifstream in(path);
        if (!in)
            return make_unconfigured_core({"no se puede leer el fichero de eventos: " + path.string()});
        return make_script_core_from_stream(id, in);
    }
    catch (...)
    {
        return make_unconfigured_core({"error interno al leer el fichero de eventos"});
    }
}

std::shared_ptr<SignalCore> make_script_core_from_text(SignalId id, std::string_view text) noexcept
{
    try
    {
        std::istringstream in{std::string(text)};
        return make_script_core_from_stream(id, in);
    }
    catch (...)
    {
        return make_unconfigured_core({"error interno al leer el texto de eventos"});
    }
}

}   // namespace degoras::mount_signal::detail
