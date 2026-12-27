// BM_ReadAhead: rendimiento de ReadAheadSource con K automático sobre series reales a tamaño real (experimento
// docs/experimentos/2026-12-26_lectura_anticipada_simulador.md).
//
// Uso: BM_ReadAhead <carpeta_serie> <camera_id> [--k N] [--max N] [--vueltas N] [--carga N] [--carga-antes 1]
//
//  - <carpeta_serie>: carpeta con los PNG y sus .txt (serie real). <camera_id>: ASI585MC (240 ms) o ASI2600MM (285 ms).
//  - --k N: fuerza K = N réplicas (por omisión, automático). --max N: tope del K automático (por omisión, 4).
//  - --vueltas N: con N > 1 activa --loop y recorre la serie N veces (mide el paso por el principio de cada vuelta).
//  - --carga N: N hilos ocupados (cálculo sobre un búfer de 16 MB por hilo) que imitan al procesado mientras se reproduce.
//    Arrancan con el primer fotograma entregado, como el procesado (el K automático se mide antes, sin carga). Con
//    `--carga-antes 1` arrancan antes de abrir, y entonces el K automático se mide con la máquina ya cargada.
//    No hay detector real en el repositorio: es una carga sintética, no la de un detector concreto.
//
// Se miden dos recorridos con make_simulator (la cadena completa del simulador, sin incidencias):
//   - Realtime, consumidor sin trabajo: a cada fotograma se le pide el siguiente enseguida. Se anota, por fotograma
//     entregado, el retraso respecto a su instante de reproducción (llegada − (primera llegada + índice × periodo)),
//     el tiempo entre entregas y los fotogramas descartados por PacedSource.
//   - Fast (sin esperas): rendimiento puro de la lectura anticipada, tiempo medio por fotograma.
//
// C++20 estándar, sin APIs de plataforma.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <numeric>
#include <string>
#include <thread>
#include <atomic>
#include <vector>

#include "degoras/simulator/simulator.hpp"

namespace
{
using Clock = std::chrono::steady_clock;
namespace sim = degoras::simulator;
namespace fsrc = frame_source;

double ms_between(Clock::time_point a, Clock::time_point b)
{
    return std::chrono::duration<double, std::milli>(b - a).count();
}

struct Summary
{
    double mean = 0, p95 = 0, max = 0;
};

Summary summarize(std::vector<double> v)
{
    Summary s;
    if (v.empty())
        return s;
    std::sort(v.begin(), v.end());
    s.mean = std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
    s.p95 = v[std::min(v.size() - 1, static_cast<std::size_t>(0.95 * static_cast<double>(v.size())))];
    s.max = v.back();
    return s;
}

/// Hilos ocupados que imitan al procesado: pasadas de suma y producto sobre un búfer propio de 16 MB.
class BusyLoad
{
public:
    explicit BusyLoad(std::size_t n)
    {
        for (std::size_t t = 0; t < n; ++t)
            threads_.emplace_back([this, t] {
                std::vector<float> buf(4u * 1024u * 1024u, 1.0f + static_cast<float>(t));
                float acc = 0.0f;
                while (!stop_.load(std::memory_order_relaxed))
                {
                    for (float& v : buf) { v = v * 1.0001f + 0.5f; acc += v; }
                    sink_.store(acc, std::memory_order_relaxed);
                }
            });
    }
    ~BusyLoad()
    {
        stop_ = true;
        for (auto& t : threads_) t.join();
    }
    BusyLoad(const BusyLoad&) = delete;
    BusyLoad& operator=(const BusyLoad&) = delete;

private:
    std::atomic<bool> stop_{false};
    std::atomic<float> sink_{0.0f};
    std::vector<std::thread> threads_;
};

}   // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::fprintf(stderr, "Uso: %s <carpeta_serie> <ASI585MC|ASI2600MM> [--k N] [--max N] [--vueltas N]\n", argv[0]);
        return 2;
    }
    sim::Scenario scenario;
    scenario.series = argv[1];
    scenario.camera_id = argv[2];
    const auto period = sim::default_frame_period(argv[2]);
    if (!period)
    {
        std::fprintf(stderr, "camera_id desconocido: %s\n", argv[2]);
        return 2;
    }
    scenario.frame_period = *period;
    std::size_t forced = 0, max_workers = 4, laps = 1, load = 0;
    bool load_before = false;
    for (int i = 3; i + 1 < argc; i += 2)
    {
        if (!std::strcmp(argv[i], "--k")) forced = static_cast<std::size_t>(std::atoi(argv[i + 1]));
        else if (!std::strcmp(argv[i], "--max")) max_workers = static_cast<std::size_t>(std::atoi(argv[i + 1]));
        else if (!std::strcmp(argv[i], "--vueltas")) laps = static_cast<std::size_t>(std::atoi(argv[i + 1]));
        else if (!std::strcmp(argv[i], "--carga")) load = static_cast<std::size_t>(std::atoi(argv[i + 1]));
        else if (!std::strcmp(argv[i], "--carga-antes")) load_before = std::atoi(argv[i + 1]) != 0;
    }
    const double period_ms = static_cast<double>(period->count());

    for (const bool realtime : {true, false})
    {
        sim::SimulatorOptions o;
        o.mode = realtime ? fsrc::PaceMode::Realtime : fsrc::PaceMode::Fast;
        o.read_ahead.workers = forced;
        o.max_workers = max_workers;
        o.loop = laps > 1;
        sim::SimulatorSetup setup = sim::make_simulator(scenario, o);
        if (!setup.source)
        {
            for (const auto& w : setup.warnings) std::fprintf(stderr, "%s\n", w.c_str());
            return 1;
        }
        std::unique_ptr<BusyLoad> busy;
        if (load > 0 && load_before)
            busy = std::make_unique<BusyLoad>(load);
        const auto t_open = Clock::now();
        if (!setup.source->open().ok)
        {
            std::fprintf(stderr, "no se pudo abrir la serie\n");
            return 1;
        }
        const double open_ms = ms_between(t_open, Clock::now());
        const sim::SimulatorStats opened = setup.control->stats();

        std::vector<double> gaps, late;
        std::uint64_t delivered = 0, total = 0, first_index = 0;
        Clock::time_point t_first{}, t_prev{};
        for (;;)
        {
            const fsrc::ReadResult r = setup.source->read(std::chrono::milliseconds(0));
            const auto now = Clock::now();
            if (r.status == fsrc::ReadStatus::EndOfSource) break;
            if (r.status == fsrc::ReadStatus::Fatal) { std::fprintf(stderr, "fallo: %s\n", r.message.c_str()); return 1; }
            if (r.status == fsrc::ReadStatus::Ok)
            {
                if (delivered == 0)
                {
                    t_first = now;
                    first_index = r.index;
                    if (load > 0 && !load_before)
                        busy = std::make_unique<BusyLoad>(load);   // el procesado empieza con el primer fotograma entregado
                }
                else
                {
                    gaps.push_back(ms_between(t_prev, now));
                    late.push_back(ms_between(t_first, now) - static_cast<double>(r.index - first_index) * period_ms);
                }
                t_prev = now;
                ++delivered;
            }
            ++total;
            if (laps > 1)
            {
                if (setup.control->stats().laps >= laps)   // vueltas completadas: se corta al llegar a las pedidas
                    setup.source->request_stop();
            }
        }
        const double total_ms = delivered > 0 ? ms_between(t_first, t_prev) : 0.0;
        const fsrc::SourceStats st = setup.source->stats();
        const sim::SimulatorStats ss = setup.control->stats();
        std::printf("%s | %s | K=%zu (%s, decodificación medida %.1f ms) | apertura %.0f ms | carga %zu hilos%s\n", argv[1],
                    realtime ? "Realtime" : "Fast", opened.read_ahead_workers,
                    forced ? "forzado" : "automático", opened.read_ahead_probe_ms, open_ms, load,
                    load > 0 ? (load_before ? " (antes de abrir)" : " (desde el primer fotograma entregado)") : "");
        const Summary g = summarize(gaps), l = summarize(late);
        std::printf("  entregados %llu, descartados %llu (de ellos decodificados %llu), vueltas %llu\n",
                    static_cast<unsigned long long>(delivered), static_cast<unsigned long long>(st.dropped),
                    static_cast<unsigned long long>(st.dropped_decoded), static_cast<unsigned long long>(ss.laps));
        std::printf("  entre entregas: media %.1f ms  p95 %.1f ms  máx %.1f ms  (periodo %.0f ms)\n", g.mean, g.p95, g.max, period_ms);
        if (realtime)
            std::printf("  retraso sobre el instante de reproducción: media %.1f ms  p95 %.1f ms  máx %.1f ms\n", l.mean, l.p95, l.max);
        else
            std::printf("  rendimiento sin esperas: %.1f ms por fotograma\n", delivered > 1 ? total_ms / static_cast<double>(delivered - 1) : 0.0);
        (void)total;
        setup.source->close();
        busy.reset();
    }
    return 0;
}
