// Incidencias por índice (simulador.md §5).

// C++ INCLUDES
#include <algorithm>
#include <string>

// PROJECT INCLUDES
#include "degoras/simulator/incident_source.hpp"

// NAMESPACES
namespace degoras::simulator
{

namespace fs = frame_source;

namespace
{

/// Trozo de la espera de `Stall`: entre trozos se comprueba si se ha pedido parar.
constexpr std::chrono::milliseconds kStallSlice{10};

/// Copia los metadatos de `base` y le pone los píxeles de `pixels` (nullptr = todo ceros). nullptr si el tamaño no cuadra.
std::shared_ptr<const fs::Frame> with_pixels(const fs::Frame& base, const fs::Frame* pixels)
{
    auto f = std::make_shared<fs::Frame>();
    f->index = base.index;
    f->pixel_format = base.pixel_format;
    f->bits_per_sample = base.bits_per_sample;
    f->white_level = base.white_level;
    f->acquisition = base.acquisition;
    f->time = base.time;
    f->series = base.series;
    f->image.width = base.image.width;
    f->image.height = base.image.height;
    f->image.bitDepth = base.image.bitDepth;
    if (pixels)
    {
        if (pixels->image.width != base.image.width || pixels->image.height != base.image.height)
            return nullptr;
        f->image.bitDepth = pixels->image.bitDepth;
        f->image.px = pixels->image.px;
    }
    else
    {
        f->image.px.assign(base.image.px.size(), 0);   // negro: cero en la escala de 16 bits de dpot
    }
    return f;
}

fs::ReadResult corrupt_result(std::uint64_t index, std::string message)
{
    fs::ReadResult r;
    r.status = fs::ReadStatus::Corrupt;
    r.index = index;
    r.message = std::move(message);
    return r;
}

}   // namespace

const char* to_string(IncidentKind kind) noexcept
{
    switch (kind)
    {
        case IncidentKind::TargetLost: return "target_lost";
        case IncidentKind::Black: return "black";
        case IncidentKind::Corrupt: return "corrupt";
        case IncidentKind::Gap: return "gap";
        case IncidentKind::Stall: return "stall";
    }
    return "?";
}

std::optional<IncidentKind> incident_kind_from_string(const std::string& text) noexcept
{
    for (IncidentKind k : {IncidentKind::TargetLost, IncidentKind::Black, IncidentKind::Corrupt, IncidentKind::Gap,
                           IncidentKind::Stall})
        if (text == to_string(k))
            return k;
    return std::nullopt;
}

// ----------------------------------------------------------------------------------------------------------------------
// IncidentControl

void IncidentControl::inject(const Incident& incident) noexcept
{
    try
    {
        std::lock_guard<std::mutex> lk(m_);
        pending_.push_back(incident);
    }
    catch (...)
    {
    }
}

bool IncidentControl::pop(Incident& out) noexcept
{
    try
    {
        std::lock_guard<std::mutex> lk(m_);
        if (pending_.empty())
            return false;
        out = std::move(pending_.front());
        pending_.pop_front();
        return true;
    }
    catch (...)
    {
        return false;
    }
}

void IncidentControl::add(IncidentKind kind, std::uint64_t n) noexcept
{
    try
    {
        std::lock_guard<std::mutex> lk(m_);
        switch (kind)
        {
            case IncidentKind::TargetLost: stats_.target_lost += n; break;
            case IncidentKind::Black: stats_.black += n; break;
            case IncidentKind::Corrupt: stats_.corrupt += n; break;
            case IncidentKind::Gap: stats_.gap += n; break;
            case IncidentKind::Stall: stats_.stall += n; break;
        }
    }
    catch (...)
    {
    }
}

IncidentStats IncidentControl::stats() const noexcept
{
    try
    {
        std::lock_guard<std::mutex> lk(m_);
        return stats_;
    }
    catch (...)
    {
        return {};
    }
}

// ----------------------------------------------------------------------------------------------------------------------
// IncidentSource

IncidentSource::IncidentSource(std::unique_ptr<fs::FrameSource> inner, IncidentConfig config)
    : inner_(std::move(inner)), cfg_(std::move(config))
{
    control_ = cfg_.control ? cfg_.control : std::make_shared<IncidentControl>();
    clock_ = cfg_.clock ? cfg_.clock : fs::make_real_clock();
    // Ordenadas por índice: el resultado no depende del orden en que el escenario las listó.
    std::stable_sort(cfg_.incidents.begin(), cfg_.incidents.end(),
                     [](const Incident& a, const Incident& b) { return a.at < b.at; });
}

fs::OpenResult IncidentSource::open() noexcept
{
    try
    {
        if (!inner_)
            return fs::OpenResult{false, "IncidentSource: sin fuente interior", {}};
        stop_ = false;
        next_index_ = 0;
        inner_pos_ = 0;
        manual_left_ = 0;
        stall_lap_.assign(cfg_.incidents.size(), 0);
        simulated_corrupt_ = 0;
        const fs::OpenResult r = inner_->open();
        opened_ = r.ok;
        return r;
    }
    catch (...)
    {
        return fs::OpenResult{false, "IncidentSource: error interno al abrir", {}};
    }
}

void IncidentSource::close() noexcept
{
    opened_ = false;
    if (inner_)
        inner_->close();
}

std::shared_ptr<const fs::SeriesInfo> IncidentSource::series_info() const noexcept
{
    return inner_ ? inner_->series_info() : nullptr;
}

void IncidentSource::request_stop() noexcept
{
    stop_ = true;
    if (inner_)
        inner_->request_stop();
}

bool IncidentSource::is_live() const noexcept
{
    return inner_ ? inner_->is_live() : false;
}

fs::SourceStats IncidentSource::stats() const noexcept
{
    fs::SourceStats s = inner_ ? inner_->stats() : fs::SourceStats{};
    s.corrupt += simulated_corrupt_.load();
    return s;
}

bool IncidentSource::skip_to(std::uint64_t index) noexcept
{
    if (!opened_ || index < next_index_)
        return false;
    next_index_ = index;
    return true;
}

IncidentSource::Plan IncidentSource::plan_for(std::uint64_t n)
{
    Plan plan;
    const std::uint64_t lap_len = cfg_.lap_length ? cfg_.lap_length->load() : 0;
    const std::uint64_t pos = lap_len > 0 ? n % lap_len : n;
    const std::uint64_t lap = lap_len > 0 ? n / lap_len : 0;
    for (std::size_t k = 0; k < cfg_.incidents.size(); ++k)
    {
        const Incident& inc = cfg_.incidents[k];
        if (inc.kind == IncidentKind::Stall)
        {
            if (inc.at == pos && stall_lap_[k] != lap + 1)
            {
                stall_lap_[k] = lap + 1;   // una sola vez por vuelta
                plan.stall = inc.stall;
            }
            continue;
        }
        const std::uint64_t len = std::max<std::uint64_t>(1, inc.frames);
        if (pos < inc.at || pos - inc.at >= len)
            continue;
        if (inc.kind == IncidentKind::Corrupt || inc.kind == IncidentKind::Gap)
        {
            if (!plan.lost_data)
                plan.lost_data = inc;
        }
        else if (inc.kind == IncidentKind::TargetLost)
        {
            if (!plan.pixels || plan.pixels->kind == IncidentKind::Black)
                plan.pixels = inc;
        }
        else if (inc.kind == IncidentKind::Black && !plan.pixels)
        {
            plan.pixels = inc;
        }
    }
    return plan;
}

bool IncidentSource::wait_stall(std::chrono::milliseconds d) noexcept
{
    try
    {
        const auto end = clock_->now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(d);
        while (!stop_)
        {
            const auto now = clock_->now();
            if (now >= end)
                return true;
            clock_->sleep_until(std::min(end, now + kStallSlice));
        }
        return false;
    }
    catch (...)
    {
        return false;
    }
}

std::optional<fs::ReadResult> IncidentSource::sync_inner(std::uint64_t n, std::chrono::milliseconds timeout)
{
    if (inner_pos_ >= n)
        return std::nullopt;
    fs::SkippableFrameSource* sk = inner_->skipper();
    if (sk && sk->skip_to(n))
    {
        inner_pos_ = n;
        return std::nullopt;
    }
    while (inner_pos_ < n)   // sin salto: se lee y se descarta
    {
        fs::ReadResult skipped = inner_->read(timeout);
        if (skipped.status != fs::ReadStatus::Ok && skipped.status != fs::ReadStatus::Corrupt)
            return skipped;
        inner_pos_ = skipped.index + 1;
    }
    return std::nullopt;
}

fs::ReadResult IncidentSource::read(std::chrono::milliseconds timeout) noexcept
{
    try
    {
        return read_impl(timeout);
    }
    catch (...)
    {
        fs::ReadResult r;
        r.status = fs::ReadStatus::Fatal;
        r.message = "IncidentSource: error interno al leer";
        return r;
    }
}

fs::ReadResult IncidentSource::read_impl(std::chrono::milliseconds timeout)
{
    fs::ReadResult r;
    if (!opened_)
    {
        r.status = fs::ReadStatus::Fatal;
        r.message = "read() sin open() previo";
        return r;
    }
    if (stop_)
    {
        r.status = fs::ReadStatus::EndOfSource;
        r.message = "parada solicitada";
        return r;
    }

    const std::uint64_t n = next_index_;
    if (cfg_.laps && cfg_.lap_length && cfg_.lap_length->load() > 0)
        cfg_.laps->store(n / cfg_.lap_length->load());

    // 1. Qué toca a este fotograma: lo inyectado a mano manda sobre el escenario.
    Plan plan = plan_for(n);
    std::optional<Incident> manual;
    if (manual_left_ == 0)
    {
        Incident next;
        if (control_->pop(next))
        {
            manual_ = std::move(next);
            manual_left_ = manual_.kind == IncidentKind::Stall ? 1 : std::max<std::uint64_t>(1, manual_.frames);
        }
    }
    if (manual_left_ > 0)
    {
        --manual_left_;
        manual = manual_;
        if (manual->kind == IncidentKind::Stall)
            plan.stall = manual->stall;
        else if (manual->kind == IncidentKind::Corrupt || manual->kind == IncidentKind::Gap)
            plan.lost_data = manual;
        else
            plan.pixels = manual;
    }

    // 2. La parada de la cámara: se espera antes de entregar el fotograma.
    std::vector<std::string> notes;
    if (plan.stall && plan.stall->count() > 0)
    {
        control_->add(IncidentKind::Stall, 1);
        notes.push_back("simulador: parada de la cámara de " + std::to_string(plan.stall->count()) + " ms");
        if (!wait_stall(*plan.stall))
        {
            r.status = fs::ReadStatus::EndOfSource;
            r.message = "parada solicitada";
            return r;
        }
    }

    // 3. Sin datos: Corrupt o Gap, sin consultar a la fuente interior.
    if (plan.lost_data)
    {
        const bool gap = plan.lost_data->kind == IncidentKind::Gap;
        control_->add(plan.lost_data->kind, 1);
        ++simulated_corrupt_;
        next_index_ = n + 1;
        r = corrupt_result(n, gap ? "Salto simulado: falta el fotograma índice " + std::to_string(n)
                                  : "Fotograma corrupto simulado (índice " + std::to_string(n) + ")");
        r.warnings = std::move(notes);
        return r;
    }

    // 4. Con datos: se lee el fotograma de la fuente interior.
    if (auto early = sync_inner(n, timeout))
        return *early;
    fs::ReadResult got = inner_->read(timeout);
    if (got.status != fs::ReadStatus::Ok && got.status != fs::ReadStatus::Corrupt)
        return got;   // fin de serie, fallo o Timeout: tal cual
    if (got.index != n)
    {
        // La fuente interior debía quedar en el fotograma n tras sync_inner(n); si no, está desincronizada y los índices
        // de las incidencias ya no valdrían: se avisa en lugar de entregar un índice equivocado.
        fs::ReadResult bad;
        bad.status = fs::ReadStatus::Fatal;
        bad.index = n;
        bad.message = "fuente interior desincronizada: se esperaba el fotograma " + std::to_string(n) + " y llegó el " +
                      std::to_string(got.index);
        return bad;
    }
    inner_pos_ = got.index + 1;
    next_index_ = got.index + 1;

    if (got.status == fs::ReadStatus::Ok && plan.pixels && got.frame)
    {
        if (plan.pixels->kind == IncidentKind::Black)
        {
            got.frame = with_pixels(*got.frame, nullptr);
            control_->add(IncidentKind::Black, 1);
            notes.push_back("simulador: imagen negra");
        }
        else
        {
            const auto it = cfg_.segments.find(plan.pixels->segment);
            std::shared_ptr<const fs::Frame> seg;
            if (it != cfg_.segments.end() && it->second)
            {
                const std::uint64_t lap_len = cfg_.lap_length ? cfg_.lap_length->load() : 0;
                seg = it->second(lap_len > 0 ? got.index % lap_len : got.index);
            }
            std::shared_ptr<const fs::Frame> merged = seg ? with_pixels(*got.frame, seg.get()) : nullptr;
            if (!merged)
            {
                ++simulated_corrupt_;
                control_->add(IncidentKind::Corrupt, 1);
                r = corrupt_result(got.index, "Blanco perdido simulado: no se pudo leer el segmento '" +
                                                  plan.pixels->segment + "' (inexistente, ilegible o de otro tamaño)");
                r.warnings = std::move(notes);
                return r;
            }
            got.frame = std::move(merged);
            control_->add(IncidentKind::TargetLost, 1);
            notes.push_back("simulador: blanco perdido (segmento '" + plan.pixels->segment + "')");
        }
    }
    for (auto& w : notes)
        got.warnings.push_back(std::move(w));
    return got;
}

}   // namespace degoras::simulator
