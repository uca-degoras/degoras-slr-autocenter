// Bucle de la serie (simulador.md §6).

// C++ INCLUDES
#include <string>

// PROJECT INCLUDES
#include "degoras/simulator/loop_source.hpp"

// NAMESPACES
namespace degoras::simulator
{

namespace fs = frame_source;

LoopSource::LoopSource(std::unique_ptr<fs::FrameSource> inner, std::shared_ptr<LapInfo> lap_info, std::uint64_t length,
                       bool count_laps)
    : inner_(std::move(inner)), info_(lap_info ? std::move(lap_info) : std::make_shared<LapInfo>()),
      length_cfg_(length), count_laps_(count_laps)
{
}

fs::OpenResult LoopSource::open() noexcept
{
    try
    {
        if (!inner_)
            return fs::OpenResult{false, "LoopSource: sin fuente interior", {}};
        stop_ = false;
        lap_ = 0;
        next_in_lap_ = 0;
        warned_no_period_ = false;
        if (length_cfg_ > 0)
            info_->length = length_cfg_;   // varias réplicas abren a la vez: todas escriben el mismo valor
        if (count_laps_)
            info_->laps = 0;
        const fs::OpenResult r = inner_->open();
        opened_ = r.ok;
        series_ = r.ok ? inner_->series_info() : nullptr;
        return r;
    }
    catch (...)
    {
        return fs::OpenResult{false, "LoopSource: error interno al abrir", {}};
    }
}

void LoopSource::close() noexcept
{
    opened_ = false;
    if (inner_)
        inner_->close();
}

std::shared_ptr<const fs::SeriesInfo> LoopSource::series_info() const noexcept
{
    return inner_ ? inner_->series_info() : nullptr;
}

void LoopSource::request_stop() noexcept
{
    stop_ = true;
    if (inner_)
        inner_->request_stop();
}

bool LoopSource::is_live() const noexcept
{
    return inner_ ? inner_->is_live() : false;
}

fs::SourceStats LoopSource::stats() const noexcept
{
    return inner_ ? inner_->stats() : fs::SourceStats{};
}

fs::SkippableFrameSource* LoopSource::skipper() noexcept
{
    return inner_ && inner_->skipper() ? this : nullptr;
}

bool LoopSource::rewind_to_lap(std::uint64_t lap, std::string& error)
{
    inner_->close();
    const fs::OpenResult o = inner_->open();   // la fuente interior solo salta hacia delante: se reabre (sin decodificar)
    if (!o.ok)
    {
        error = o.message;
        return false;
    }
    if (stop_)
        inner_->request_stop();   // open() borra la petición de parada de la fuente interior
    lap_ = lap;
    next_in_lap_ = 0;
    if (count_laps_)
        info_->laps = lap_;
    return true;
}

fs::ReadResult LoopSource::shifted(fs::ReadResult r) const
{
    const std::uint64_t len = info_->length.load();
    r.index = lap_ * len + r.index;
    if (!r.frame)
        return r;
    auto f = std::make_shared<fs::Frame>(*r.frame);
    f->index = r.index;
    if (series_ && series_->frame_period && f->time.utc)
    {
        const auto shift = std::chrono::duration_cast<fs::TimePoint::duration>(
            *series_->frame_period * static_cast<std::int64_t>(len * lap_));
        *f->time.utc += shift;
        if (f->time.since_series_start)
            *f->time.since_series_start += std::chrono::duration_cast<fs::Nanos>(
                *series_->frame_period * static_cast<std::int64_t>(len * lap_));
    }
    r.frame = std::move(f);
    return r;
}

fs::ReadResult LoopSource::read(std::chrono::milliseconds timeout) noexcept
{
    try
    {
        return read_impl(timeout);
    }
    catch (...)
    {
        fs::ReadResult r;
        r.status = fs::ReadStatus::Fatal;
        r.message = "LoopSource: error interno al leer";
        return r;
    }
}

fs::ReadResult LoopSource::read_impl(std::chrono::milliseconds timeout)
{
    fs::ReadResult r;
    if (!opened_)
    {
        r.status = fs::ReadStatus::Fatal;
        r.message = "read() sin open() previo";
        return r;
    }
    for (int attempts = 0; attempts < 2; ++attempts)
    {
        r = inner_->read(timeout);
        if (r.status == fs::ReadStatus::Ok || r.status == fs::ReadStatus::Corrupt)
        {
            const std::uint64_t raw_index = r.index;
            next_in_lap_ = r.index + 1;
            if (lap_ > 0 && info_->length.load() > 0)
                r = shifted(std::move(r));
            if (lap_ > 0 && raw_index == 0)   // primer fotograma de una vuelta nueva
            {
                r.warnings.push_back("simulador: empieza la vuelta " + std::to_string(lap_ + 1) +
                                     " de la serie (hora original + duración de la serie × vuelta)");
                if (!(series_ && series_->frame_period) && !warned_no_period_)
                {
                    warned_no_period_ = true;
                    r.warnings.push_back("simulador: la serie no tiene periodo, la hora no se desplaza en las vueltas");
                }
            }
            return r;
        }
        if (r.status != fs::ReadStatus::EndOfSource || stop_ || next_in_lap_ == 0)
            return r;   // fallo, parada o serie vacía
        // Fin natural de la vuelta: su longitud es el número de índices que ha dado.
        if (info_->length.load() == 0)
            info_->length = next_in_lap_;
        std::string error;
        if (!rewind_to_lap(lap_ + 1, error))
        {
            r = fs::ReadResult{};
            r.status = fs::ReadStatus::Fatal;
            r.message = "LoopSource: no se pudo volver a abrir la serie: " + error;
            return r;
        }
    }
    r = fs::ReadResult{};
    r.status = fs::ReadStatus::EndOfSource;
    r.message = "la serie no entrega ningún fotograma al volver a empezar";
    return r;
}

bool LoopSource::skip_to(std::uint64_t index) noexcept
{
    try
    {
        if (!opened_ || !inner_)
            return false;
        fs::SkippableFrameSource* sk = inner_->skipper();
        if (!sk)
            return false;
        const std::uint64_t len = info_->length.load();
        if (len == 0)
        {
            const bool ok = sk->skip_to(index);   // primera vuelta, longitud aún desconocida: el índice es el de la fuente
            if (ok)
                next_in_lap_ = index;
            return ok;
        }
        // skip_to(i) se traduce a i mod N, con la vuelta i / N.
        const std::uint64_t lap = index / len, pos = index % len;
        if (lap < lap_ || (lap == lap_ && pos < next_in_lap_))
            return false;
        if (lap > lap_)
        {
            std::string error;
            if (next_in_lap_ > 0 && !rewind_to_lap(lap, error))   // en el principio ya no hace falta reabrir
                return false;
            lap_ = lap;
            if (count_laps_)
                info_->laps = lap_;
        }
        if (pos > next_in_lap_ && !inner_->skipper()->skip_to(pos))
            return false;
        next_in_lap_ = pos;
        return true;
    }
    catch (...)
    {
        return false;
    }
}

}   // namespace degoras::simulator
