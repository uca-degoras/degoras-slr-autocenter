// Composición del simulador (simulador.md §4, §6 y §7).

// C++ INCLUDES
#include <algorithm>
#include <cstdio>
#include <cctype>
#include <filesystem>

// PROJECT INCLUDES
#include "degoras/simulator/simulator.hpp"

// NAMESPACES
namespace degoras::simulator
{

namespace fs = frame_source;
namespace stdfs = std::filesystem;

namespace
{

/// Número de PNG de una carpeta (0 si no existe o no se puede leer).
std::uint64_t count_pngs(const std::string& dir) noexcept
{
    try
    {
        std::error_code ec;
        std::uint64_t n = 0;
        for (const auto& e : stdfs::directory_iterator(dir, ec))
        {
            std::string ext = e.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return std::tolower(ch); });
            if (e.is_regular_file(ec) && ext == ".png")
                ++n;
        }
        return n;
    }
    catch (...)
    {
        return 0;
    }
}

/// Lee fotogramas de una serie alternativa, por índice, con una `PngSequenceSource` propia (hacia delante; si el índice
/// pedido queda atrás, o la serie se acaba, reabre). El índice se toma módulo el número de PNG de la carpeta.
class SegmentReader
{
public:
    SegmentReader(fs::PngSequenceConfig config, std::uint64_t count) : cfg_(std::move(config)), count_(count) {}

    std::shared_ptr<const fs::Frame> at(std::uint64_t index) noexcept
    {
        try
        {
            if (count_ == 0)
                return nullptr;
            const std::uint64_t want = index % count_;
            if (!src_ || want < pos_)
            {
                src_ = std::make_unique<fs::PngSequenceSource>(cfg_);
                if (!src_->open().ok)
                {
                    src_.reset();
                    return nullptr;
                }
                pos_ = 0;
            }
            if (want > pos_)
            {
                fs::SkippableFrameSource* sk = src_->skipper();
                if (!sk || !sk->skip_to(want))
                {
                    src_.reset();
                    return nullptr;
                }
                pos_ = want;
            }
            const fs::ReadResult r = src_->read(std::chrono::milliseconds(0));
            if (r.status == fs::ReadStatus::Ok || r.status == fs::ReadStatus::Corrupt)
                pos_ = r.index + 1;
            else
                src_.reset();
            return r.status == fs::ReadStatus::Ok ? r.frame : nullptr;
        }
        catch (...)
        {
            return nullptr;
        }
    }

private:
    fs::PngSequenceConfig cfg_;
    std::uint64_t count_;
    std::unique_ptr<fs::PngSequenceSource> src_;
    std::uint64_t pos_ = 0;
};

/// Señal de montura del simulador: los eventos del escenario (por índice, módulo la longitud de la vuelta con --loop) y,
/// desde que la interfaz la toca, el control manual.
class SimulatedMount final : public mount_signal::MountSignal
{
public:
    SimulatedMount(std::unique_ptr<mount_signal::MountSignal> scripted, mount_signal::ManualMount manual,
                   std::shared_ptr<std::atomic<bool>> manual_used, std::shared_ptr<LapInfo> lap, bool loop)
        : scripted_(std::move(scripted)), manual_(std::move(manual)), manual_used_(std::move(manual_used)),
          lap_(std::move(lap)), loop_(loop)
    {
    }

    mount_signal::MountReading read(const fs::FrameTime& time, std::uint64_t index) noexcept override
    {
        if (manual_used_->load())
            return manual_.signal->read(time, index);
        if (!scripted_)
            return {};   // NotConfigured, sin corte
        const std::uint64_t len = loop_ ? lap_->length.load() : 0;
        return scripted_->read(time, len > 0 ? index % len : index);
    }
    void reset() noexcept override
    {
        if (scripted_)
            scripted_->reset();
        manual_.signal->reset();
    }
    mount_signal::SignalStats stats() const noexcept override { return scripted_ ? scripted_->stats() : mount_signal::SignalStats{}; }
    std::vector<std::string> warnings() const noexcept override
    {
        return scripted_ ? scripted_->warnings() : std::vector<std::string>{};
    }

private:
    std::unique_ptr<mount_signal::MountSignal> scripted_;
    mount_signal::ManualMount manual_;
    std::shared_ptr<std::atomic<bool>> manual_used_;
    std::shared_ptr<LapInfo> lap_;
    bool loop_;
};

class ControlImpl final : public SimulatorControl
{
public:
    ControlImpl(std::shared_ptr<IncidentControl> incidents, std::shared_ptr<mount_signal::ManualControl> manual,
                std::shared_ptr<std::atomic<bool>> manual_used, std::shared_ptr<const ReadAheadInfo> read_ahead,
                std::shared_ptr<LapInfo> lap)
        : incidents_(std::move(incidents)), manual_(std::move(manual)), manual_used_(std::move(manual_used)),
          read_ahead_(std::move(read_ahead)), lap_(std::move(lap))
    {
    }

    void inject(const Incident& incident) noexcept override { incidents_->inject(incident); }
    void set_mount_active(bool active) noexcept override
    {
        manual_->set_active(active);
        manual_used_->store(true);
    }
    SimulatorStats stats() const noexcept override
    {
        SimulatorStats s;
        s.incidents = incidents_->stats();
        s.read_ahead_workers = read_ahead_->workers.load();
        s.read_ahead_probe_ms = read_ahead_->probe_ms.load();
        s.laps = lap_->laps.load();
        return s;
    }

private:
    std::shared_ptr<IncidentControl> incidents_;
    std::shared_ptr<mount_signal::ManualControl> manual_;
    std::shared_ptr<std::atomic<bool>> manual_used_;
    std::shared_ptr<const ReadAheadInfo> read_ahead_;
    std::shared_ptr<LapInfo> lap_;
};

/// Fotogramas que se leen, como mucho, para estimar el periodo por las horas de la serie. SUPUESTO: con 8 sobra para una
/// mediana y la lectura (una decodificación cada uno) no se alarga demasiado.
constexpr std::size_t kPeriodProbeFrames = 8;
/// Fotogramas válidos mínimos (con hora) para fiarse de la mediana.
constexpr std::size_t kPeriodMinValid = 3;

struct PeriodChoice
{
    std::optional<std::chrono::milliseconds> period;
    std::string origin;   // de dónde salió, para `warnings`
};

/// Periodo de la serie, por este orden [Decidido, 26/12/2026]: 1. `frame_period_ms` del escenario; 2. la mediana de las
/// diferencias entre las horas de la serie (con al menos 3 fotogramas válidos); 3. la tabla por cámara
/// (`default_frame_period`, SUPUESTO pendiente de confirmar con el ROA). Sin periodo, `period` queda vacío.
PeriodChoice choose_period(const Scenario& scenario, const fs::PngSequenceConfig& cfg) noexcept
{
    PeriodChoice c;
    try
    {
        if (scenario.frame_period)
        {
            c.period = scenario.frame_period;
            c.origin = "frame_period_ms del escenario";
            return c;
        }
        // La sonda no lleva periodo: solo las horas que no lo necesitan (frame_times.csv o AVI) salen válidas.
        fs::PngSequenceConfig probe_cfg = cfg;
        probe_cfg.frame_period.reset();
        fs::PngSequenceSource probe(probe_cfg);
        std::vector<std::pair<std::uint64_t, std::int64_t>> times;   // (índice, ns desde la época)
        std::size_t reads = 0;
        if (probe.open().ok)
        {
            while (reads < kPeriodProbeFrames)
            {
                const fs::ReadResult r = probe.read(std::chrono::milliseconds(0));
                if (r.status == fs::ReadStatus::EndOfSource || r.status == fs::ReadStatus::Fatal)
                    break;
                ++reads;
                if (r.status == fs::ReadStatus::Ok && r.frame && r.frame->time.utc)
                    times.emplace_back(r.index, std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                    r.frame->time.utc->time_since_epoch()).count());
                if (times.empty() && reads >= kPeriodMinValid)
                    break;   // la serie no trae horas propias: no se gastan más decodificaciones
            }
            probe.close();
        }
        if (times.size() >= kPeriodMinValid)
        {
            std::vector<std::int64_t> diffs;   // ns por fotograma entre horas consecutivas
            for (std::size_t i = 1; i < times.size(); ++i)
                diffs.push_back((times[i].second - times[i - 1].second) /
                                static_cast<std::int64_t>(times[i].first - times[i - 1].first));
            std::sort(diffs.begin(), diffs.end());
            const std::int64_t median = diffs[diffs.size() / 2];
            const auto ms = std::chrono::milliseconds((median + 500000) / 1000000);
            if (ms.count() > 0)
            {
                c.period = ms;
                c.origin = "mediana de las diferencias entre las horas de " + std::to_string(times.size()) + " fotogramas de la serie";
                return c;
            }
        }
        if (scenario.camera_id)
            if (const auto d = default_frame_period(*scenario.camera_id))
            {
                c.period = d;
                c.origin = "tabla por camera_id " + *scenario.camera_id + " (SUPUESTO pendiente de confirmar con el ROA)";
            }
    }
    catch (...)
    {
        c.period.reset();
    }
    return c;
}

/// Lee la serie entera, en orden y con una sola fuente (sin réplicas), y la devuelve como lista de fotogramas, o explica
/// por qué no cabe. Estima el tiempo total con la decodificación medida de los primeros fotogramas (se descarta el primero,
/// que calienta la caché de ficheros) y avisa en `warnings` si pasa de `warn_ms`.
bool preload_series(fs::FrameSource& chain, std::size_t max_mb, std::uint64_t frame_count, fs::Clock& clock,
                    std::int64_t warn_ms, std::vector<std::string>& warnings,
                    std::vector<std::shared_ptr<const fs::Frame>>& out, std::string& error)
{
    const fs::OpenResult o = chain.open();
    if (!o.ok)
    {
        error = o.message;
        return false;
    }
    const std::uint64_t budget = static_cast<std::uint64_t>(max_mb) * 1024ULL * 1024ULL;
    std::uint64_t bytes = 0;
    std::vector<double> read_ms;   // de los primeros fotogramas, para la estimación
    bool estimated = false;
    for (;;)
    {
        const auto t0 = clock.now();
        fs::ReadResult r = chain.read(std::chrono::milliseconds(0));
        if (r.status == fs::ReadStatus::EndOfSource)
            break;
        if (!estimated)
        {
            read_ms.push_back(std::chrono::duration<double, std::milli>(clock.now() - t0).count());
            if (read_ms.size() >= 3 || frame_count <= read_ms.size())
            {
                std::vector<double> use(read_ms.begin() + (read_ms.size() > 1 ? 1 : 0), read_ms.end());
                std::sort(use.begin(), use.end());
                const double decode_ms = use[use.size() / 2];
                const double total_ms = decode_ms * static_cast<double>(frame_count);
                estimated = true;
                if (total_ms > static_cast<double>(warn_ms))
                {
                    char text[160];
                    std::snprintf(text, sizeof text,
                                  "la precarga tardará ≈ %.1f s (%llu fotogramas × %.0f ms de decodificación medida): pasa de %.0f s",
                                  total_ms / 1000.0, static_cast<unsigned long long>(frame_count), decode_ms,
                                  static_cast<double>(warn_ms) / 1000.0);
                    warnings.push_back(text);
                }
            }
        }
        if (r.status != fs::ReadStatus::Ok)
        {
            error = "la precarga exige una serie sin fotogramas corruptos (fallo en el fotograma " +
                    std::to_string(r.index) + ": " + r.message + ")";
            chain.close();
            return false;
        }
        bytes += static_cast<std::uint64_t>(r.frame->image.px.size()) * sizeof(std::uint16_t);
        if (bytes > budget)
        {
            error = "la serie no cabe en la precarga: pasa de " + std::to_string(max_mb) + " MB tras " +
                    std::to_string(out.size() + 1) + " fotogramas";
            chain.close();
            return false;
        }
        out.push_back(std::move(r.frame));
    }
    chain.close();
    if (out.empty())
    {
        error = "la serie no tiene fotogramas";
        return false;
    }
    return true;
}

}   // namespace

SimulatorSetup make_simulator(const Scenario& scenario, const SimulatorOptions& options) noexcept
{
    SimulatorSetup setup;
    try
    {
        const auto fail = [&setup](std::string message) {
            setup.warnings.push_back(std::move(message));
            setup.source.reset();
            setup.mount.reset();
            setup.control.reset();
            return std::move(setup);
        };

        // 1. Comprobaciones: las carpetas existen y tienen PNG, y hay periodo.
        const std::uint64_t frame_count = count_pngs(scenario.series);
        if (frame_count == 0)
            return fail("la carpeta de la serie no existe o no tiene ficheros PNG: " + scenario.series);
        fs::PngSequenceConfig base_cfg;
        base_cfg.directory = scenario.series;
        base_cfg.camera_id = scenario.camera_id;
        const PeriodChoice period = choose_period(scenario, base_cfg);
        if (!period.period)
            return fail("no se pudo fijar el periodo de la serie: falta frame_period_ms, la serie no trae horas propias "
                        "(al menos 3 fotogramas con hora) y camera_id no está en la tabla");
        setup.warnings.push_back("periodo de la serie: " + std::to_string(period.period->count()) + " ms (" + period.origin + ")");
        base_cfg.frame_period = std::chrono::duration_cast<fs::Nanos>(*period.period);

        IncidentConfig incident_cfg;
        for (const ScenarioSegment& g : scenario.segments)
        {
            const std::uint64_t n = count_pngs(g.series);
            if (n == 0)
                return fail("la carpeta del segmento '" + g.name + "' no existe o no tiene ficheros PNG: " + g.series);
            fs::PngSequenceConfig cfg = base_cfg;
            cfg.directory = g.series;
            auto reader = std::make_shared<SegmentReader>(std::move(cfg), n);
            incident_cfg.segments[g.name] = [reader](std::uint64_t index) { return reader->at(index); };
        }

        // 2. Lista explícita de incidencias (el escenario aleatorio se expande aquí).
        setup.resolved = expand_incidents(scenario, frame_count);
        for (const Incident& inc : setup.resolved)
            if (inc.kind == IncidentKind::TargetLost && !incident_cfg.segments.count(inc.segment))
                return fail("la incidencia en el fotograma " + std::to_string(inc.at) + " usa un segmento desconocido: '" +
                            inc.segment + "'");

        // 3. La cadena: PngSequenceSource → [LoopSource] → ReadAheadSource → IncidentSource → PacedSource. El bucle va
        // DEBAJO de la lectura anticipada (una instancia por réplica): `skip_to(i)` se traduce a `i mod N` y el primer
        // fotograma de cada vuelta se decodifica por adelantado como los demás. Con la serie precargada no hay réplicas:
        // PngSequenceSource (una vez) → MemoryFrameSource → [LoopSource] → IncidentSource → PacedSource, con K = 1.
        const auto lap = std::make_shared<LapInfo>();
        std::unique_ptr<fs::FrameSource> chain;
        std::shared_ptr<const ReadAheadInfo> ra_info;
        if (options.preload_max_mb > 0)
        {
            if (options.read_ahead.workers != 0)
                setup.warnings.push_back("la precarga no usa lectura anticipada: se ignora el K forzado (" +
                                         std::to_string(options.read_ahead.workers) + ")");
            fs::PngSequenceSource loader(base_cfg);
            std::vector<std::shared_ptr<const fs::Frame>> frames;
            std::string error;
            const std::shared_ptr<fs::Clock> clock = options.clock ? options.clock : fs::make_real_clock();
            if (!preload_series(loader, options.preload_max_mb, frame_count, *clock, options.preload_warn_ms,
                                setup.warnings, frames, error))
                return fail("precarga: " + error);
            const std::uint64_t n = frames.size();
            chain = std::make_unique<fs::MemoryFrameSource>(std::move(frames));
            if (options.loop)
                chain = std::make_unique<LoopSource>(std::move(chain), lap, n, false);
            const auto info = std::make_shared<ReadAheadInfo>();
            info->workers = 1;
            ra_info = info;
        }
        else
        {
            const bool loop = options.loop;
            auto replica = [base_cfg, loop, lap, frame_count]() -> std::unique_ptr<fs::FrameSource> {
                auto png = std::make_unique<fs::PngSequenceSource>(base_cfg);
                if (!loop)
                    return png;
                return std::make_unique<LoopSource>(std::move(png), lap, frame_count, false);
            };
            ReadAheadConfig ra_cfg = options.read_ahead;
            ra_cfg.max_workers = options.max_workers;
            auto read_ahead = std::make_unique<ReadAheadSource>(std::move(replica), ra_cfg);
            ra_info = read_ahead->info();
            chain = std::move(read_ahead);
        }
        if (options.loop)
        {
            incident_cfg.lap_length = std::shared_ptr<std::atomic<std::uint64_t>>(lap, &lap->length);
            incident_cfg.laps = std::shared_ptr<std::atomic<std::uint64_t>>(lap, &lap->laps);
        }

        incident_cfg.incidents = setup.resolved;
        incident_cfg.clock = options.clock;
        incident_cfg.control = std::make_shared<IncidentControl>();
        const std::shared_ptr<IncidentControl> incident_control = incident_cfg.control;
        auto incident_source = std::make_unique<IncidentSource>(std::move(chain), std::move(incident_cfg));
        setup.source = std::make_unique<fs::PacedSource>(std::move(incident_source), options.mode, options.speed, options.clock);

        // 4. Señal de montura: el guion del escenario por índice, desde memoria, y el control manual.
        std::unique_ptr<mount_signal::MountSignal> scripted;
        const std::string events = mount_events_text(scenario);
        if (!events.empty())
            scripted = mount_signal::make_scripted_mount_from_text(events);
        mount_signal::ManualMount manual = mount_signal::make_manual_mount();
        const auto manual_used = std::make_shared<std::atomic<bool>>(false);
        const std::shared_ptr<mount_signal::ManualControl> manual_control = manual.control;
        setup.mount = std::make_unique<SimulatedMount>(std::move(scripted), std::move(manual), manual_used, lap, options.loop);
        if (scenario.mount.empty())
            setup.warnings.push_back("el escenario no tiene eventos de montura: la señal queda sin configurar hasta que la interfaz la toque");
        else
            for (const std::string& w : setup.mount->warnings())
                setup.warnings.push_back("montura: " + w);

        setup.control = std::make_shared<ControlImpl>(incident_control, manual_control, manual_used, ra_info, lap);
        return setup;
    }
    catch (...)
    {
        SimulatorSetup failed;
        failed.warnings.push_back("error interno al componer el simulador");
        return failed;
    }
}

}   // namespace degoras::simulator
