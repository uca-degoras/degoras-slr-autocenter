// Sumideros: «último gana» con un consumidor lento (el procesado no se bloquea y el consumidor recibe el último
// resultado), CallbackSink y entrega en orden con CollectingSink bajo carga (arquitectura.md §6.2).

// C++ INCLUDES
#include <atomic>
#include <cstdio>
#include <thread>

// PROJECT INCLUDES
#include "session_support.hpp"

using namespace pt;

namespace
{

void test_latest_wins_with_slow_consumer()
{
    constexpr std::uint64_t kFrames = 500;
    MemConfig m = memory_config(kFrames, series_585());
    std::atomic<std::uint64_t> notified{0};
    auto sink = std::make_shared<core::LatestSink>([&] { ++notified; });
    core::Session session(std::move(m.config), sink);

    // Consumidor lento: 20 ms por resultado (500 resultados llevarían 10 s si el procesado tuviera que esperarle).
    std::atomic<bool> got_final{false};
    std::uint64_t taken = 0, last_index = 0;
    tracking::SessionState last_state = tracking::SessionState::Running;
    std::thread consumer([&] {
        while (!got_final)
        {
            auto o = sink->wait_take(milliseconds(2000));
            if (!o) break;
            ++taken;
            last_index = o->result.frame_index;
            last_state = o->result.session_state;
            if (o->result.session_state != tracking::SessionState::Running) got_final = true;
            std::this_thread::sleep_for(milliseconds(20));
        }
    });
    const auto t = Clock::now();
    CHECK(session.start());
    CHECK(session.wait_finished(milliseconds(5000)));
    const double processing_ms = ms_since(t);
    session.join();
    consumer.join();
    std::printf("procesado de %llu fotogramas con consumidor lento: %.1f ms; el consumidor tomó %llu\n",
                static_cast<unsigned long long>(kFrames), processing_ms, static_cast<unsigned long long>(taken));

    CHECK(processing_ms < 2000.0);   // el procesado no esperó al consumidor (≥ 10 s si lo hubiera hecho)
    CHECK(sink->pushed() == kFrames + 1 && notified == kFrames + 1);
    CHECK(sink->overwritten() > 0 && taken < kFrames + 1);   // se descartó presentación...
    CHECK(taken + sink->overwritten() <= kFrames + 1);
    CHECK(got_final && last_state == tracking::SessionState::Finished);   // ...pero el último resultado sí llega
    (void)last_index;
    CHECK(sink->latest() && sink->latest()->result.session_state == tracking::SessionState::Finished);
    CHECK(session.state() == tracking::SessionState::Finished);
}

void test_latest_sink_basic()
{
    core::LatestSink sink;
    CHECK(!sink.take() && !sink.latest() && !sink.wait_take(milliseconds(1)));
    auto make = [](std::uint64_t k) {
        auto o = std::make_shared<core::FrameOutput>();
        o->result.frame_index = k;
        return std::shared_ptr<const core::FrameOutput>(o);
    };
    sink.push(make(1));
    sink.push(make(2));
    sink.push(make(3));
    CHECK(sink.overwritten() == 2 && sink.pushed() == 3);
    auto t = sink.take();
    CHECK(t && t->result.frame_index == 3 && !sink.take());   // ya entregado
    CHECK(sink.latest()->result.frame_index == 3);
    sink.push(make(4));
    CHECK(sink.wait_take(milliseconds(1))->result.frame_index == 4);
}

void test_callback_sink_and_ordering_under_load()
{
    constexpr std::uint64_t kFrames = 2000;
    MemConfig m = memory_config(kFrames, series_585());
    std::vector<std::uint64_t> seen;
    std::thread::id producer;
    auto sink = std::make_shared<core::CallbackSink>([&](std::shared_ptr<const core::FrameOutput> o) {
        producer = std::this_thread::get_id();
        seen.push_back(o->result.frame_index);   // solo lo toca el hilo de procesado: no hace falta mutex
    });
    core::Session session(std::move(m.config), sink);
    CHECK(session.start());
    CHECK(session.wait_finished(milliseconds(10000)));
    session.join();
    CHECK(seen.size() == kFrames + 1 && producer != std::this_thread::get_id());   // se llama en el hilo de procesado
    for (std::uint64_t k = 0; k < kFrames; ++k) CHECK(seen[static_cast<std::size_t>(k)] == k);
}

/// Un consumidor que toma mientras el procesado empuja (carrera deliberada): sin pérdidas incoherentes ni bloqueos.
void test_concurrent_producer_consumer()
{
    constexpr std::uint64_t kFrames = 5000;
    MemConfig m = memory_config(kFrames, series_585());
    auto sink = std::make_shared<core::LatestSink>();
    core::Session session(std::move(m.config), sink);
    std::atomic<bool> stop{false};
    std::uint64_t prev = 0;
    bool monotonic = true;
    std::thread consumer([&] {
        while (!stop)
        {
            if (auto o = sink->take())
            {
                if (o->result.frame_index < prev) monotonic = false;   // nunca se ve un resultado más viejo que el anterior
                prev = o->result.frame_index;
            }
        }
    });
    CHECK(session.start());
    CHECK(session.wait_finished(milliseconds(10000)));
    session.join();
    stop = true;
    consumer.join();
    CHECK(monotonic && sink->pushed() == kFrames + 1);
}

}   // namespace

int main()
{
    test_latest_sink_basic();
    test_latest_wins_with_slow_consumer();
    test_callback_sink_and_ordering_under_load();
    test_concurrent_producer_consumer();
    std::puts("IT_SessionSinks: OK");
    return 0;
}
