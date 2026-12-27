// request_stop: para en un tiempo acotado a mitad de serie y con PacedSource en Realtime (la espera del ritmo se
// despierta). Parada limpia: último resultado Finished, join sin colgarse, destructor seguro (arquitectura.md §6.3).

// C++ INCLUDES
#include <cstdio>

// PROJECT INCLUDES
#include "session_support.hpp"

using namespace pt;

namespace
{

constexpr double kStopBoundMs = 1000.0;   // cota amplia para máquinas lentas; en la práctica son unos milisegundos

void check_clean_end(core::CollectingSink& sink)
{
    const auto out = sink.snapshot();
    CHECK(!out.empty());
    const auto& last = out.back()->result;
    CHECK(last.session_state == tracking::SessionState::Finished && last.input_status == tracking::InputStatus::Finished);
    for (std::size_t i = 0; i + 1 < out.size(); ++i) CHECK(out[i]->result.session_state == tracking::SessionState::Running);
}

void test_stop_mid_series()
{
    constexpr std::uint64_t kFrames = 100000;
    MemConfig m = memory_config(kFrames, series_585(), std::chrono::microseconds(200));
    auto sink = std::make_shared<core::CollectingSink>();
    core::Session session(std::move(m.config), sink);
    CHECK(session.start());
    CHECK(wait_until([&] { return sink->size() > 30; }, milliseconds(5000)));
    const auto t = Clock::now();
    session.request_stop();
    session.request_stop();   // repetible
    CHECK(session.wait_finished(milliseconds(5000)));
    const double elapsed = ms_since(t);
    std::printf("parada a mitad de serie: %.1f ms\n", elapsed);
    CHECK(elapsed < kStopBoundMs);
    session.join();
    CHECK(sink->size() < kFrames && session.state() == tracking::SessionState::Finished);
    check_clean_end(*sink);
}

/// Con PacedSource en Realtime y una espera de 10 s entre fotogramas (y un plazo de lectura de 30 s), solo
/// request_stop puede despertar la lectura.
void test_stop_wakes_realtime_wait()
{
    auto series = make_series("ASI585MC", 3840, 2160, fs::PixelFormat::BayerRGGB);
    series->frame_period = std::chrono::duration_cast<fs::Nanos>(std::chrono::seconds(10));
    MemConfig m = memory_config(5, series);
    m.config.source = std::make_unique<fs::PacedSource>(std::make_unique<fs::MemoryFrameSource>(memory_frames(5, series)),
                                                         fs::PaceMode::Realtime);
    m.config.read_timeout = milliseconds(30000);
    auto sink = std::make_shared<core::CollectingSink>();
    core::Session session(std::move(m.config), sink);
    CHECK(session.start());
    CHECK(wait_until([&] { return sink->size() >= 1; }, milliseconds(5000)));   // el primero llega en seguida
    std::this_thread::sleep_for(milliseconds(50));                              // ahora el hilo espera al segundo
    CHECK(!session.finished());
    const auto t = Clock::now();
    session.request_stop();
    CHECK(session.wait_finished(milliseconds(5000)));
    const double elapsed = ms_since(t);
    std::printf("parada con PacedSource Realtime (espera de 10 s): %.1f ms\n", elapsed);
    CHECK(elapsed < kStopBoundMs);
    session.join();
    check_clean_end(*sink);
}

/// El destructor para y hace join: no cuelga ni deja el hilo con la fuente destruida.
void test_destructor_stops()
{
    auto series = make_series("ASI585MC", 3840, 2160, fs::PixelFormat::BayerRGGB);
    series->frame_period = std::chrono::duration_cast<fs::Nanos>(std::chrono::seconds(10));
    MemConfig m = memory_config(5, series);
    m.config.source = std::make_unique<fs::PacedSource>(std::make_unique<fs::MemoryFrameSource>(memory_frames(5, series)),
                                                         fs::PaceMode::Realtime);
    m.config.read_timeout = milliseconds(30000);
    auto sink = std::make_shared<core::CollectingSink>();
    const auto t = Clock::now();
    {
        core::Session session(std::move(m.config), sink);
        CHECK(session.start());
        CHECK(wait_until([&] { return sink->size() >= 1; }, milliseconds(5000)));
    }   // ~Session
    CHECK(ms_since(t) < 5000.0);
    check_clean_end(*sink);
}

/// Parada antes de empezar y parada pedida antes de la apertura: la sesión termina bien.
void test_stop_before_start_and_without_start()
{
    {
        MemConfig m = memory_config(1000, series_585());
        auto sink = std::make_shared<core::CollectingSink>();
        core::Session session(std::move(m.config), sink);
        session.request_stop();   // antes de start(); open() borraría la parada, así que la sesión la repite
        CHECK(session.start());
        CHECK(session.wait_finished(milliseconds(5000)));
        session.join();
        CHECK(sink->size() < 1000 && session.state() == tracking::SessionState::Finished);
        check_clean_end(*sink);
    }
    {
        MemConfig m = memory_config(10, series_585());
        core::Session session(std::move(m.config), nullptr);   // sin sumidero; sin start(): el destructor no cuelga
        session.request_stop();
        session.join();
        CHECK(!session.started());
    }
}

}   // namespace

int main()
{
    test_stop_mid_series();
    test_stop_wakes_realtime_wait();
    test_destructor_stops();
    test_stop_before_start_and_without_start();
    std::puts("IT_SessionStop: OK");
    return 0;
}
