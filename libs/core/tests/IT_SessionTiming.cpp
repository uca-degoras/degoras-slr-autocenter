// Medida de la issue 18: tiempo por fotograma (lectura y procesado: media, mediana y máximo) con el detector de prueba.
// Se imprime para docs/experimentos/; solo falla ante cotas holgadas que delatarían un fallo grave, no una máquina lenta.

// C++ INCLUDES
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <numeric>

// PROJECT INCLUDES
#include "session_support.hpp"

using namespace pt;

namespace
{

struct Summary { double mean, median, max; };

Summary summarize(std::vector<double> v)
{
    std::sort(v.begin(), v.end());
    const double mean = std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
    return {mean, v[v.size() / 2], v.back()};
}

void print(const char* what, const Summary& s)
{
    std::printf("  %-22s media %8.4f ms   mediana %8.4f ms   máximo %8.4f ms\n", what, s.mean, s.median, s.max);
}

constexpr std::uint64_t kFrames = 20000;

void test_timing_direct_and_threaded()
{
    // 1) Pipeline::step en el hilo de la prueba, con tiempos por fotograma (para la mediana).
    {
        MemConfig m = memory_config(kFrames, series_585());
        core::Pipeline p(std::move(m.config));
        CHECK(p.open().ok);
        std::vector<double> rd, pr;
        rd.reserve(kFrames); pr.reserve(kFrames);
        for (std::uint64_t k = 0; k < kFrames; ++k)
        {
            (void)p.step();
            rd.push_back(p.last_timing().read_ms);
            pr.push_back(p.last_timing().process_ms);
        }
        std::puts("Pipeline::step, MemoryFrameSource, detector de prueba:");
        print("lectura", summarize(rd));
        print("procesado", summarize(pr));
        CHECK(summarize(pr).median < 5.0);   // cota holgadísima: el pipeline solo suma microsegundos
    }
    // 2) Session en su hilo: media y máximo acumulados, incluida la entrega al sumidero fuera de lo medido.
    {
        MemConfig m = memory_config(kFrames, series_585());
        auto sink = std::make_shared<core::LatestSink>();
        core::Session session(std::move(m.config), sink);
        CHECK(session.start() && session.wait_finished(milliseconds(60000)));
        session.join();
        const core::SessionStats s = session.stats();
        CHECK(s.frames == kFrames + 1);
        std::puts("Session (hilo propio, sumidero «último gana»):");
        std::printf("  %-22s media %8.4f ms   máximo %8.4f ms\n", "lectura", s.read_mean_ms, s.read_max_ms);
        std::printf("  %-22s media %8.4f ms   máximo %8.4f ms\n", "procesado", s.process_mean_ms, s.process_max_ms);
        CHECK(s.process_mean_ms < 5.0);
        CHECK(s.read_max_ms >= s.read_mean_ms && s.process_max_ms >= s.process_mean_ms);
    }
    // 3) Con un detector que tarda 2 ms por fotograma (para comprobar que la medida separa lectura y procesado).
    {
        constexpr std::uint64_t kFew = 200;
        MemConfig m = memory_config(kFew, series_585(), std::chrono::microseconds(2000));
        core::Session session(std::move(m.config), nullptr);
        CHECK(session.start() && session.wait_finished(milliseconds(60000)));
        session.join();
        const core::SessionStats s = session.stats();
        std::printf("Detector de 2 ms: lectura %.4f ms, procesado %.4f ms (media)\n", s.read_mean_ms, s.process_mean_ms);
        CHECK(s.process_mean_ms > 1.5 && s.read_mean_ms < s.process_mean_ms);
    }
}

/// Lo mismo con PngSequenceSource sobre las series sintéticas de tests/data/ (recortes de 512×512, RAW8): la lectura
/// incluye abrir y decodificar el PNG y leer su .txt. NO es el tamaño de las cámaras reales (3840×2160 y 6248×4176), así
/// que el coste de decodificación real (arquitectura.md §6.5) sigue sin medirse. Si no hay datos, se dice y se sigue.
void test_timing_png_series()
{
    namespace stdfs = std::filesystem;
    const char* dirs[] = {"tests/data/sinteticas/585mc_muestra", "tests/data/sinteticas/rasa_muestra"};
    constexpr int kPasses = 40;   // cada pasada recorre la serie completa con una fuente nueva
    for (const char* dir : dirs)
    {
        if (!stdfs::is_directory(dir)) { std::printf("Serie %s: no hay datos, se omite\n", dir); continue; }
        std::vector<double> rd, pr;
        int w = 0, h = 0;
        std::size_t frames = 0;
        for (int pass = 0; pass < kPasses; ++pass)
        {
            fs::PngSequenceConfig scfg;
            scfg.directory = dir;
            scfg.frame_period = std::chrono::duration_cast<fs::Nanos>(std::chrono::milliseconds(285));
            core::PipelineConfig cfg;
            cfg.source = std::make_unique<fs::PngSequenceSource>(scfg);
            cfg.detector = std::make_unique<SteadyDetector>(256.0, 256.0);
            cfg.calibration = load_calibration();
            cfg.params = test_params();
            core::Pipeline p(std::move(cfg));
            if (!p.open().ok) { std::printf("Serie %s: no se pudo abrir, se omite\n", dir); break; }
            for (;;)
            {
                const auto r = p.step();
                if (r.session_state != tracking::SessionState::Running) break;
                if (const auto f = p.last_frame()) { w = f->series->width; h = f->series->height; }
                rd.push_back(p.last_timing().read_ms);
                pr.push_back(p.last_timing().process_ms);
            }
        }
        if (rd.empty()) continue;
        frames = rd.size();
        std::printf("PngSequenceSource, %s (%d×%d, %zu lecturas en %d pasadas):\n", dir, w, h, frames, kPasses);
        print("lectura (PNG)", summarize(rd));
        print("procesado", summarize(pr));
        CHECK(frames == 5u * kPasses);
        CHECK(summarize(pr).median < 5.0);
    }
}

}   // namespace

int main()
{
    test_timing_direct_and_threaded();
    test_timing_png_series();
    std::puts("IT_SessionTiming: OK");
    return 0;
}
