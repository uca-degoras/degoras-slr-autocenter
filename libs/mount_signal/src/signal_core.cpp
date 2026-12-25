// Piezas comunes: avisos acotados, hora UTC del mensaje, señal sin configurar y señal manual.

// C++ INCLUDES
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

// PROJECT INCLUDES
#include "signal_core.hpp"

// NAMESPACES
namespace degoras::mount_signal::detail
{

namespace
{

constexpr std::size_t kMaxWarnings = 64;

/// Años aceptables en una hora UTC (SUPUESTO, ver utc_in_range): 1970 ≤ año < 2200.
constexpr std::int64_t kMinYear = 1970;
constexpr std::int64_t kMaxYear = 2200;

/// Días desde 1970-01-01 de una fecha civil (algoritmo de H. Hinnant). No depende de <chrono> calendar de C++20,
/// que no todas las bibliotecas estándar del entorno traen.
std::int64_t days_from_civil(std::int64_t y, unsigned m, unsigned d) noexcept
{
    y -= m <= 2;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

bool leap(std::int64_t y) noexcept { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

/// Lee exactamente `n` dígitos de `text` desde `pos`.
bool digits(const std::string& text, std::size_t& pos, std::size_t n, std::int64_t& out) noexcept
{
    if (pos + n > text.size())
        return false;
    std::int64_t v = 0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const char c = text[pos + i];
        if (c < '0' || c > '9')
            return false;
        v = v * 10 + (c - '0');
    }
    pos += n;
    out = v;
    return true;
}

bool expect(const std::string& text, std::size_t& pos, char c) noexcept
{
    if (pos >= text.size() || text[pos] != c)
        return false;
    ++pos;
    return true;
}

/// Señal sin configurar (senales_externas.md §5): NotConfigured y sin corte. Lleva, si los hay, los avisos del error
/// de configuración que la dejó así.
class UnconfiguredCore final : public SignalCore
{
public:
    explicit UnconfiguredCore(std::vector<std::string> warnings)
    {
        for (auto& w : warnings)
            log_.add(std::move(w));
    }
    RawReading read(const frame_source::FrameTime&, std::uint64_t) noexcept override { return {}; }
    void reset() noexcept override {}
    SignalStats stats() const noexcept override { return {}; }
    std::vector<std::string> warnings() const noexcept override { return log_.all(); }

private:
    WarningLog log_;
};

/// Señal manual (§6a): el último valor puesto con set_active, en el momento de la lectura (regla 3 de §3.4). No hay
/// enlace, así que nunca hay corte (§3.3).
class ManualCore final : public SignalCore, public ManualControl
{
public:
    RawReading read(const frame_source::FrameTime&, std::uint64_t) noexcept override
    {
        return {true, active_.load(), false};
    }
    // SUPUESTO: una sesión nueva empieza con la montura quieta.
    void reset() noexcept override { active_ = false; }
    SignalStats stats() const noexcept override { return {}; }
    std::vector<std::string> warnings() const noexcept override { return {}; }
    void set_active(bool active) noexcept override { active_ = active; }

private:
    std::atomic<bool> active_{false};
};

}   // namespace

void WarningLog::add(std::string text) noexcept
{
    try
    {
        if (items_.size() >= kMaxWarnings)
            items_.erase(items_.begin());
        items_.push_back(std::move(text));
    }
    catch (...)
    {
        // Sin memoria para el aviso: se pierde el aviso, no la señal.
    }
}

std::vector<std::string> WarningLog::all() const noexcept
{
    try
    {
        return items_;
    }
    catch (...)
    {
        return {};
    }
}

bool utc_in_range(std::chrono::system_clock::time_point t) noexcept
{
    using namespace std::chrono;
    // Límite inferior EXCLUSIVO: la hora 1970-01-01T00:00:00Z es la de un SysTime{} sin inicializar, así que cuenta como
    // imposible (nadie manda una señal real en la época de Unix).
    const auto lo = system_clock::time_point(duration_cast<system_clock::duration>(seconds(0)));
    const auto hi = system_clock::time_point(duration_cast<system_clock::duration>(seconds(days_from_civil(kMaxYear, 1, 1) * 86400)));
    return t > lo && t < hi;
}

bool parse_utc(const std::string& text, std::chrono::system_clock::time_point& out) noexcept
{
    using namespace std::chrono;
    std::size_t pos = 0;
    std::int64_t y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (!digits(text, pos, 4, y) || !expect(text, pos, '-') || !digits(text, pos, 2, mo) || !expect(text, pos, '-') ||
        !digits(text, pos, 2, d) || !expect(text, pos, 'T') || !digits(text, pos, 2, h) || !expect(text, pos, ':') ||
        !digits(text, pos, 2, mi) || !expect(text, pos, ':') || !digits(text, pos, 2, s))
        return false;
    std::int64_t frac_ns = 0;
    if (pos < text.size() && text[pos] == '.')
    {
        ++pos;
        std::size_t n = 0;
        std::int64_t scale = 100000000;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9')
        {
            if (n < 9)
                frac_ns += (text[pos] - '0') * scale, scale /= 10;
            ++pos;
            ++n;
        }
        if (n == 0)
            return false;
    }
    if (!expect(text, pos, 'Z') || pos != text.size())
        return false;
    static const unsigned kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    // El año se valida ANTES de calcular los segundos y de convertir a nanosegundos: con un año enorme, days_from_civil
    // y la conversión a nanosegundos desbordarían (UB). Es el mismo rango que utc_in_range.
    if (y < kMinYear || y >= kMaxYear)
        return false;
    if (mo < 1 || mo > 12 || d < 1 || h > 23 || mi > 59 || s > 59)
        return false;
    const std::int64_t dim = kDays[mo - 1] + ((mo == 2 && leap(y)) ? 1 : 0);
    if (d > dim)
        return false;
    const std::int64_t secs = days_from_civil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d)) * 86400 + h * 3600 + mi * 60 + s;
    const auto tp = system_clock::time_point(duration_cast<system_clock::duration>(seconds(secs) + nanoseconds(frac_ns)));
    if (!utc_in_range(tp))
        return false;
    out = tp;
    return true;
}

std::shared_ptr<SignalCore> make_unconfigured_core(std::vector<std::string> warnings) noexcept
{
    try
    {
        return std::make_shared<UnconfiguredCore>(std::move(warnings));
    }
    catch (...)
    {
        return nullptr;
    }
}

std::shared_ptr<SignalCore> make_manual_core(std::shared_ptr<ManualControl>& control) noexcept
{
    try
    {
        auto core = std::make_shared<ManualCore>();
        control = core;
        return core;
    }
    catch (...)
    {
        return nullptr;
    }
}

}   // namespace degoras::mount_signal::detail
