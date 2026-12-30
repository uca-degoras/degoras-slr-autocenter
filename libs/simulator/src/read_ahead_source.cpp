// Lectura anticipada con K réplicas y buffer de reordenación (simulador.md §4.3).

// C++ INCLUDES
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// PROJECT INCLUDES
#include "degoras/simulator/read_ahead_source.hpp"

// NAMESPACES
namespace degoras::simulator
{

namespace fs = frame_source;

namespace
{

/// Espera máxima a que las réplicas tengan los primeros fotogramas listos al abrir. Evita colgar `open()` si una
/// lectura no termina nunca; si vence, se abre igualmente (las lecturas esperarán lo que haga falta).
constexpr std::chrono::seconds kPrefillTimeout{30};

double median(std::vector<double> v)
{
    std::sort(v.begin(), v.end());
    return v.size() % 2 ? v[v.size() / 2] : 0.5 * (v[v.size() / 2 - 1] + v[v.size() / 2]);
}

fs::ReadResult make_status(fs::ReadStatus status, std::string message, std::uint64_t index = 0)
{
    fs::ReadResult r;
    r.status = status;
    r.index = index;
    r.message = std::move(message);
    return r;
}

}   // namespace

struct ReadAheadSource::Impl
{
    Factory factory;
    ReadAheadConfig cfg;
    std::shared_ptr<ReadAheadInfo> info = std::make_shared<ReadAheadInfo>();

    // Todo lo de abajo hasta `threads` lo protege `m`. Los hilos de las réplicas solo tocan sus fuentes fuera del cerrojo.
    mutable std::mutex m;
    std::condition_variable cv_consumer;    // el consumidor espera un fotograma, el fin o la parada
    std::condition_variable cv_worker;      // las réplicas esperan sitio en la ventana, la parada o el cierre
    bool opened = false;
    bool stop = false;                      // request_stop(): persiste hasta el siguiente open()
    bool closing = false;
    std::uint64_t next_out = 0;             // índice del siguiente fotograma a entregar
    std::map<std::uint64_t, fs::ReadResult> ready;   // decodificados, por índice
    std::optional<std::uint64_t> end_index; // desde este índice no hay más fotogramas (o falló una réplica)
    std::size_t workers = 1;                // K
    std::uint64_t window = 0;               // K + depth: una réplica solo decodifica índices < next_out + window
    bool skippable = false;
    std::vector<std::unique_ptr<fs::FrameSource>> replicas;
    std::vector<std::thread> threads;
    std::shared_ptr<const fs::SeriesInfo> series;
    fs::SourceStats stats;
    std::optional<std::size_t> cached_workers;   // K medido en el primer open(): los siguientes lo reutilizan

    Impl(Factory f, ReadAheadConfig c) : factory(std::move(f)), cfg(std::move(c)) {}

    // ------------------------------------------------------------------------------------------------------------------
    // Hilo de una réplica
    void worker(std::size_t j) noexcept
    {
        try
        {
            fs::FrameSource& src = *replicas[j];
            fs::SkippableFrameSource* skipper = skippable ? src.skipper() : nullptr;
            std::uint64_t pos = 0;   // siguiente índice de ESTA fuente
            for (;;)
            {
                std::uint64_t i = 0;
                {
                    std::unique_lock<std::mutex> lk(m);
                    for (;;)
                    {
                        if (closing || stop)
                            return;
                        const std::uint64_t c = std::max(next_out, pos);
                        i = c + ((j + workers - c % workers) % workers);   // el primer i >= c con i ≡ j (mod K)
                        if (end_index && *end_index <= i)
                        {
                            cv_worker.wait(lk, [&] { return closing || stop; });   // esta réplica ya no tiene trabajo
                            return;
                        }
                        if (i < next_out + window)
                            break;
                        cv_worker.wait(lk);
                    }
                }

                fs::ReadResult r;
                bool skip_failed = false;
                if (i > pos && skipper)
                {
                    if (skipper->skip_to(i))
                        pos = i;
                    else
                    {
                        skip_failed = true;   // se entrega el error en su turno
                        r = make_status(fs::ReadStatus::Fatal, "la réplica no pudo saltar al fotograma " + std::to_string(i), i);
                    }
                }
                if (!skip_failed)
                {
                    r = src.read(std::chrono::milliseconds(0));
                    if (r.status == fs::ReadStatus::Timeout)
                    {
                        // Las fuentes de fichero no devuelven Timeout (fuente_fotogramas.md §4): esperar o reintentar aquí
                        // taparía un fallo de la fuente interior, así que se entrega como error.
                        r = make_status(fs::ReadStatus::Fatal,
                                        "la fuente interior devolvió Timeout en el fotograma " + std::to_string(i) +
                                            ": ReadAheadSource es para fuentes de fichero, que no lo devuelven",
                                        i);
                    }
                    else if (r.status == fs::ReadStatus::Ok || r.status == fs::ReadStatus::Corrupt)
                    {
                        if (r.index != i)
                        {
                            // SUPUESTO: tras skip_to(i), read() da el fotograma i (o Corrupt con índice i si falta). Si no,
                            // la réplica está desincronizada: se avisa en lugar de entregar un índice equivocado.
                            r = make_status(fs::ReadStatus::Fatal,
                                            "réplica desincronizada: se esperaba el fotograma " + std::to_string(i) +
                                                " y llegó el " + std::to_string(r.index),
                                            i);
                        }
                        pos = i + 1;
                    }
                }

                std::lock_guard<std::mutex> lk(m);
                if (closing || stop)
                    return;
                if (r.status == fs::ReadStatus::EndOfSource)
                {
                    end_index = end_index ? std::min(*end_index, i) : i;
                }
                else
                {
                    if (r.status == fs::ReadStatus::Fatal)
                    {
                        end_index = end_index ? std::min(*end_index, i + 1) : i + 1;   // tras el error, fin de serie
                        // Esta réplica no vuelve a pedir el índice del error: sin esto lo releería (y sobrescribiría el
                        // mensaje) hasta que el consumidor lo recogiera.
                        pos = std::max(pos, i + 1);
                    }
                    r.index = i;
                    if (i >= next_out)   // si el consumidor ya saltó más allá (skip_to), el resultado no vale
                        ready[i] = std::move(r);
                }
                cv_consumer.notify_all();
            }
        }
        catch (...)
        {
            try
            {
                std::lock_guard<std::mutex> lk(m);
                if (!ready.count(next_out))
                    ready[next_out] = make_status(fs::ReadStatus::Fatal, "ReadAheadSource: error interno en una réplica", next_out);
                end_index = end_index ? std::min(*end_index, next_out + 1) : next_out + 1;
                cv_consumer.notify_all();
            }
            catch (...)
            {
            }
        }
    }

    // ------------------------------------------------------------------------------------------------------------------
    /// Mide cuánto tarda la decodificación en la fuente de prueba. Devuelve el tiempo en ms (0 si no se pudo medir).
    double measure(fs::FrameSource& probe)
    {
        const std::shared_ptr<fs::Clock> clock = cfg.clock ? cfg.clock : fs::make_real_clock();
        const std::size_t wanted = std::max<std::size_t>(1, cfg.probe_frames);
        std::vector<double> times;
        for (std::size_t k = 0; k < wanted; ++k)
        {
            const auto t0 = clock->now();
            const fs::ReadResult r = probe.read(std::chrono::milliseconds(0));
            const auto t1 = clock->now();
            if (r.status != fs::ReadStatus::Ok)
                break;
            times.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
        }
        if (times.empty())
            return 0.0;
        if (times.size() >= 2)
            times.erase(times.begin());   // el primero paga la caché de ficheros
        return median(times);
    }

    void stop_and_join()
    {
        std::vector<std::thread> to_join;
        {
            std::lock_guard<std::mutex> lk(m);
            closing = true;
            opened = false;
            for (auto& r : replicas)
                if (r)
                    r->request_stop();   // despierta una lectura en curso de la fuente interior
            to_join = std::move(threads);
            threads.clear();
        }
        cv_worker.notify_all();
        cv_consumer.notify_all();
        for (auto& t : to_join)
            if (t.joinable())
                t.join();
        std::lock_guard<std::mutex> lk(m);
        for (auto& r : replicas)
            if (r)
                r->close();
        replicas.clear();
        ready.clear();
        end_index.reset();
        series.reset();
        info->workers = 0;
    }
};

ReadAheadSource::ReadAheadSource(Factory make_replica, ReadAheadConfig config)
    : impl_(std::make_unique<Impl>(std::move(make_replica), std::move(config)))
{
}

ReadAheadSource::~ReadAheadSource()
{
    close();
}

fs::OpenResult ReadAheadSource::open() noexcept
{
    try
    {
        Impl& d = *impl_;
        d.stop_and_join();   // un open() empieza siempre de cero (fuente_fotogramas.md §4)
        {
            std::lock_guard<std::mutex> lk(d.m);
            d.closing = false;
            d.stop = false;
            d.next_out = 0;
            d.ready.clear();
            d.end_index.reset();
            d.stats = fs::SourceStats{};
        }
        if (!d.factory)
            return fs::OpenResult{false, "ReadAheadSource: sin fábrica de réplicas", {}};

        fs::OpenResult result;
        result.ok = true;

        // Réplica de prueba: abre la serie, dice si se puede saltar y, si K es automático, mide la decodificación.
        std::shared_ptr<const fs::SeriesInfo> series;
        bool skippable = false;
        double probe_ms = 0.0;
        std::size_t K = 1;
        bool automatic = false;
        {
            std::unique_ptr<fs::FrameSource> probe = d.factory();
            if (!probe)
                return fs::OpenResult{false, "ReadAheadSource: la fábrica no devolvió una fuente", {}};
            const fs::OpenResult o = probe->open();
            if (!o.ok)
                return o;
            result.warnings = o.warnings;
            series = probe->series_info();
            skippable = probe->skipper() != nullptr;
            if (!skippable)
            {
                K = 1;
                result.warnings.push_back("ReadAheadSource: la fuente no ofrece skip_to, una sola réplica (K = 1)");
            }
            else if (d.cfg.workers > 0)
            {
                K = d.cfg.workers;
            }
            else if (d.cached_workers)
            {
                K = *d.cached_workers;
                automatic = true;
            }
            else
            {
                probe_ms = d.measure(*probe);
                automatic = true;
                const double period_ms =
                    series && series->frame_period
                        ? std::chrono::duration<double, std::milli>(*series->frame_period).count()
                        : 0.0;
                if (probe_ms > 0.0 && period_ms > 0.0)
                    K = static_cast<std::size_t>(std::ceil(probe_ms / period_ms)) + 1;   // [Decidido, 26/12/2026]
                else
                {
                    // SUPUESTO: sin medida o sin periodo no hay con qué calcular K; dos réplicas son un mínimo prudente.
                    K = 2;
                    result.warnings.push_back("ReadAheadSource: no se pudo calcular K (sin medida o sin periodo), se usa K = 2");
                }
                K = std::min(K, std::max<std::size_t>(1, d.cfg.max_workers));
                d.cached_workers = K;
            }
            probe->close();
        }
        K = std::max<std::size_t>(1, K);

        // Las K réplicas.
        std::vector<std::unique_ptr<fs::FrameSource>> replicas;
        for (std::size_t j = 0; j < K; ++j)
        {
            std::unique_ptr<fs::FrameSource> r = d.factory();
            if (!r)
                return fs::OpenResult{false, "ReadAheadSource: la fábrica no devolvió una fuente", {}};
            const fs::OpenResult o = r->open();
            if (!o.ok)
            {
                for (auto& x : replicas)
                    x->close();
                return o;
            }
            replicas.push_back(std::move(r));
        }

        {
            std::lock_guard<std::mutex> lk(d.m);
            d.workers = K;
            d.window = K + d.cfg.depth;
            d.skippable = skippable;
            d.replicas = std::move(replicas);
            d.series = series;
            d.info->workers = K;
            d.info->probe_ms = probe_ms;
            d.info->automatic = automatic;
        }
        try
        {
            for (std::size_t j = 0; j < K; ++j)
            {
                std::lock_guard<std::mutex> lk(d.m);   // los hilos arrancan bloqueados hasta que se suelte el cerrojo
                d.threads.emplace_back([&d, j] { d.worker(j); });
            }
        }
        catch (...)
        {
            d.stop_and_join();
            return fs::OpenResult{false, "ReadAheadSource: no se pudieron lanzar los hilos de lectura", {}};
        }

        // Precarga: K fotogramas listos (o el fin de la serie, o una parada) antes de devolver el control.
        {
            std::unique_lock<std::mutex> lk(d.m);
            // «El fin cabe entre lo ya entregado y lo listo»: `next_out + ready.size()`. Aquí `next_out` vale 0 (se puso a 0
            // arriba y nadie ha leído aún), así que es lo mismo que la comparación con `ready.size()` de antes.
            d.cv_consumer.wait_for(lk, kPrefillTimeout, [&] {
                return d.stop || d.closing || (d.end_index && *d.end_index <= d.next_out + d.ready.size()) ||
                       d.ready.size() >= K;
            });
            d.opened = true;
        }
        result.warnings.push_back("ReadAheadSource: K = " + std::to_string(K) + (automatic ? " (automático" : " (forzado") +
                                  (probe_ms > 0.0 ? ", decodificación medida " + std::to_string(probe_ms) + " ms)" : ")"));
        return result;
    }
    catch (...)
    {
        try
        {
            impl_->stop_and_join();
        }
        catch (...)
        {
        }
        return fs::OpenResult{false, "ReadAheadSource: error interno al abrir", {}};
    }
}

void ReadAheadSource::close() noexcept
{
    try
    {
        impl_->stop_and_join();
    }
    catch (...)
    {
    }
}

std::shared_ptr<const fs::SeriesInfo> ReadAheadSource::series_info() const noexcept
{
    try
    {
        std::lock_guard<std::mutex> lk(impl_->m);
        return impl_->opened ? impl_->series : nullptr;
    }
    catch (...)
    {
        return nullptr;
    }
}

fs::ReadResult ReadAheadSource::read(std::chrono::milliseconds) noexcept
{
    try
    {
        Impl& d = *impl_;
        std::unique_lock<std::mutex> lk(d.m);
        if (!d.opened && !d.closing && !d.stop)
            return make_status(fs::ReadStatus::Fatal, "read() sin open() previo");
        for (;;)
        {
            // Por contrato `close()` lo llama el consumidor y solo `request_stop()` es seguro desde otro hilo
            // (fuente_fotogramas.md §4), pero se tolera un `close()` ajeno: sin esta comprobación, un `read()` dormido sin
            // fotograma listo seguiría durmiendo para siempre tras el cierre.
            if (d.stop || d.closing || !d.opened)
                return make_status(fs::ReadStatus::EndOfSource, "parada solicitada");
            // Desde `end_index` no hay más fotogramas: tras un error o el fin, lo que otra réplica ya hubiera decodificado
            // más allá no se entrega.
            if (d.end_index && *d.end_index <= d.next_out)
                return make_status(fs::ReadStatus::EndOfSource, "");
            const auto it = d.ready.find(d.next_out);
            if (it != d.ready.end())
            {
                fs::ReadResult r = std::move(it->second);
                d.ready.erase(it);
                ++d.next_out;
                if (r.status == fs::ReadStatus::Ok)
                    ++d.stats.delivered;
                else if (r.status == fs::ReadStatus::Corrupt)
                    ++d.stats.corrupt;
                lk.unlock();
                d.cv_worker.notify_all();   // hay sitio en la ventana
                return r;
            }
            // Las fuentes de fichero no devuelven Timeout (fuente_fotogramas.md §4): se espera lo que haga falta.
            d.cv_consumer.wait(lk);
        }
    }
    catch (...)
    {
        return make_status(fs::ReadStatus::Fatal, "ReadAheadSource: error interno al leer");
    }
}

void ReadAheadSource::request_stop() noexcept
{
    try
    {
        Impl& d = *impl_;
        {
            std::lock_guard<std::mutex> lk(d.m);
            d.stop = true;
            for (auto& r : d.replicas)
                if (r)
                    r->request_stop();
        }
        d.cv_consumer.notify_all();
        d.cv_worker.notify_all();
    }
    catch (...)
    {
    }
}

fs::SourceStats ReadAheadSource::stats() const noexcept
{
    try
    {
        std::lock_guard<std::mutex> lk(impl_->m);
        return impl_->stats;
    }
    catch (...)
    {
        return {};
    }
}

fs::SkippableFrameSource* ReadAheadSource::skipper() noexcept
{
    try
    {
        std::lock_guard<std::mutex> lk(impl_->m);
        return impl_->opened && impl_->skippable ? this : nullptr;
    }
    catch (...)
    {
        return nullptr;
    }
}

bool ReadAheadSource::skip_to(std::uint64_t index) noexcept
{
    try
    {
        Impl& d = *impl_;
        {
            std::lock_guard<std::mutex> lk(d.m);
            if (!d.opened || !d.skippable || index < d.next_out)
                return false;
            d.ready.erase(d.ready.begin(), d.ready.lower_bound(index));
            d.next_out = index;
        }
        d.cv_worker.notify_all();
        d.cv_consumer.notify_all();
        return true;
    }
    catch (...)
    {
        return false;
    }
}

std::shared_ptr<const ReadAheadInfo> ReadAheadSource::info() const noexcept
{
    return impl_->info;
}

}   // namespace degoras::simulator
