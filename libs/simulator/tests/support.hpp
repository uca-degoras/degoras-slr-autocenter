// Utilidades de los tests del simulador: una fuente falsa (con o sin salto, con Corrupt, con retardos y compuertas por
// fotograma), un reloj controlado y atajos para vaciar fuentes y comparar secuencias.

#pragma once

// C++ INCLUDES
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <string>
#include <vector>

// PROJECT INCLUDES
#include "check.h"
#include "frame_source/frame_source.hpp"

namespace st
{

namespace fs = frame_source;
using std::chrono::milliseconds;

/// 2026-10-28T19:18:00Z
inline fs::TimePoint t0() { return fs::TimePoint(std::chrono::seconds(1793215080)); }

/// Reloj controlado: el tiempo solo avanza con advance() o con sleep_until(). Seguro entre hilos.
class ManualClock final : public fs::Clock
{
public:
    std::chrono::steady_clock::time_point now() const override
    {
        return std::chrono::steady_clock::time_point(std::chrono::nanoseconds(ns_.load()) + std::chrono::seconds(1000));
    }
    void sleep_until(std::chrono::steady_clock::time_point t) override
    {
        const std::int64_t target = std::chrono::duration_cast<std::chrono::nanoseconds>(t - std::chrono::steady_clock::time_point(std::chrono::seconds(1000))).count();
        std::int64_t cur = ns_.load();
        while (cur < target && !ns_.compare_exchange_weak(cur, target)) {}
    }
    void advance(milliseconds d) { ns_ += std::chrono::duration_cast<std::chrono::nanoseconds>(d).count(); }
    double elapsed_ms() const { return static_cast<double>(ns_.load()) / 1e6; }

private:
    std::atomic<std::int64_t> ns_{0};
};

/// Contadores compartidos entre las réplicas de una fuente falsa.
struct Counters
{
    std::atomic<int> alive{0};            // objetos FakeSource vivos
    std::atomic<int> opened{0};           // open() correctos
    std::atomic<int> reads_in_flight{0};  // lecturas simultáneas ahora mismo
    std::atomic<int> max_in_flight{0};    // máximo de lecturas simultáneas
    std::atomic<std::uint64_t> reads{0};  // lecturas hechas
};

/// Cómo es la serie falsa.
struct FakeSpec
{
    std::uint64_t frames = 10;
    std::set<std::uint64_t> corrupt;          // índices que dan Corrupt (con su índice, como un hueco)
    std::set<std::uint64_t> fatal;            // índices que dan Fatal
    std::set<std::uint64_t> timeout;          // índices que dan Timeout (una fuente de fichero real no lo hace)
    bool skippable = true;
    bool with_period = true;
    milliseconds period{250};
    bool refuse_open = false;
    /// Se llama dentro de read() para el fotograma `index`, antes de devolverlo (retardos, compuertas, relojes).
    std::function<void(std::uint64_t index)> on_read;
    std::shared_ptr<Counters> counters = std::make_shared<Counters>();
};

/// Fotograma falso: imagen 8×8 con `px[0] = index + 1` (para reconocerlo) y `px[1] = 1000` («el objeto»), con la serie
/// declarada de la ASI585MC (para que la calibración real enlace).
inline std::shared_ptr<fs::SeriesInfo> make_series(const FakeSpec& spec)
{
    auto s = std::make_shared<fs::SeriesInfo>();
    s->source_name = "falsa";
    s->camera_id = "ASI585MC";
    s->width = 3840;
    s->height = 2160;
    s->sensor_pattern = fs::PixelFormat::BayerRGGB;
    s->colour_format = "RAW8";
    if (spec.with_period)
        s->frame_period = std::chrono::duration_cast<fs::Nanos>(spec.period);
    return s;
}

inline std::shared_ptr<const fs::Frame> make_frame(std::uint64_t k, const std::shared_ptr<const fs::SeriesInfo>& series,
                                                    milliseconds period = milliseconds(250))
{
    auto f = std::make_shared<fs::Frame>();
    f->index = k;
    f->series = series;
    f->image.width = 8;
    f->image.height = 8;
    f->image.bitDepth = 8;
    f->image.px.assign(64, 0);
    f->image.px[0] = static_cast<std::uint16_t>(k + 1);
    f->image.px[1] = 1000;
    f->time.utc = t0() + std::chrono::duration_cast<fs::TimePoint::duration>(period * static_cast<std::int64_t>(k));
    f->time.quality = fs::TimeQuality::Measured;
    f->time.since_series_start = std::chrono::duration_cast<fs::Nanos>(period * static_cast<std::int64_t>(k));
    return f;
}

class FakeSource final : public fs::FrameSource, public fs::SkippableFrameSource
{
public:
    explicit FakeSource(FakeSpec spec) : spec_(std::move(spec)) { ++spec_.counters->alive; }
    ~FakeSource() override { --spec_.counters->alive; }

    fs::OpenResult open() noexcept override
    {
        if (spec_.refuse_open)
            return fs::OpenResult{false, "apertura rechazada (prueba)", {}};
        cursor_ = 0;
        stop_ = false;
        opened_ = true;
        series_ = make_series(spec_);
        ++spec_.counters->opened;
        return fs::OpenResult{true, "", {}};
    }
    void close() noexcept override { opened_ = false; }
    std::shared_ptr<const fs::SeriesInfo> series_info() const noexcept override { return opened_ ? series_ : nullptr; }
    fs::ReadResult read(milliseconds) noexcept override
    {
        fs::ReadResult r;
        if (!opened_) return r;   // Fatal por defecto
        if (stop_) { r.status = fs::ReadStatus::EndOfSource; r.message = "parada solicitada"; return r; }
        if (cursor_ >= spec_.frames) { r.status = fs::ReadStatus::EndOfSource; return r; }
        const std::uint64_t k = cursor_++;
        const int now = ++spec_.counters->reads_in_flight;
        int prev = spec_.counters->max_in_flight.load();
        while (prev < now && !spec_.counters->max_in_flight.compare_exchange_weak(prev, now)) {}
        ++spec_.counters->reads;
        if (spec_.on_read) spec_.on_read(k);
        --spec_.counters->reads_in_flight;
        r.index = k;
        if (spec_.timeout.count(k)) { r.status = fs::ReadStatus::Timeout; return r; }
        if (spec_.fatal.count(k)) { r.status = fs::ReadStatus::Fatal; r.message = "fallo fatal (prueba)"; return r; }
        if (spec_.corrupt.count(k)) { r.status = fs::ReadStatus::Corrupt; r.message = "corrupto (prueba)"; return r; }
        r.status = fs::ReadStatus::Ok;
        r.frame = make_frame(k, series_, spec_.period);
        return r;
    }
    void request_stop() noexcept override { stop_ = true; }
    bool is_live() const noexcept override { return false; }
    fs::SourceStats stats() const noexcept override { return {}; }
    fs::SkippableFrameSource* skipper() noexcept override { return spec_.skippable ? this : nullptr; }
    bool skip_to(std::uint64_t index) noexcept override
    {
        if (!opened_ || index < cursor_) return false;
        cursor_ = index;
        return true;
    }

private:
    FakeSpec spec_;
    std::uint64_t cursor_ = 0;
    bool opened_ = false;
    std::atomic<bool> stop_{false};
    std::shared_ptr<const fs::SeriesInfo> series_;
};

inline std::function<std::unique_ptr<fs::FrameSource>()> factory_of(const FakeSpec& spec)
{
    return [spec]() -> std::unique_ptr<fs::FrameSource> { return std::make_unique<FakeSource>(spec); };
}

/// Lo que importa de una lectura, para comparar secuencias.
struct Seen
{
    fs::ReadStatus status;
    std::uint64_t index;
    std::uint16_t first_px;      // image.px[0] (0 si no hay imagen)
    bool operator==(const Seen& o) const { return status == o.status && index == o.index && first_px == o.first_px; }
};

inline Seen seen_of(const fs::ReadResult& r)
{
    return Seen{r.status, r.index,
                static_cast<std::uint16_t>(r.frame && !r.frame->image.px.empty() ? r.frame->image.px[0] : 0)};
}

/// Lee hasta EndOfSource (o Fatal, o `limit` lecturas) y devuelve lo visto.
inline std::vector<Seen> drain(fs::FrameSource& src, std::size_t limit = 100000)
{
    std::vector<Seen> out;
    for (std::size_t i = 0; i < limit; ++i)
    {
        const fs::ReadResult r = src.read(milliseconds(0));
        if (r.status == fs::ReadStatus::EndOfSource) break;
        out.push_back(seen_of(r));
        if (r.status == fs::ReadStatus::Fatal) break;
    }
    return out;
}

/// Espera (con sondeo corto) a que `cond` sea verdadera, hasta `timeout`.
template <typename F>
bool wait_until(F cond, milliseconds timeout)
{
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < end)
    {
        if (cond()) return true;
        std::this_thread::sleep_for(milliseconds(1));
    }
    return cond();
}

}   // namespace st
