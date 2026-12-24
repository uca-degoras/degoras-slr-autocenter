// Ninguna llamada lanza (estados.md §13 test 10; senales_externas.md §7): inyección de fallos y accesos desde varios
// hilos a la señal por mensajes.

// C++ INCLUDES
#include <cstdio>
#include <limits>
#include <memory>
#include <random>
#include <thread>
#include <vector>

// PROJECT INCLUDES
#include "support.hpp"

using namespace ms_test;

namespace
{

constexpr auto kMount = SignalId::Mount;

void test_impossible_times()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = make_message_mount(SignalParams{}, clock);
    mm.sink->push(msg(kMount, true, 0, 1));
    const SysTime extremes[] = {SysTime::min(), SysTime::max(), SysTime{}, SysTime::min() + std::chrono::hours(1),
                                SysTime::max() - std::chrono::hours(1)};
    std::uint64_t seq = 2;
    for (const SysTime& t : extremes)
    {
        mm.sink->push(SignalMessage{kMount, false, t, seq++});
        frame_source::FrameTime ft;
        ft.utc = t;
        ft.uncertainty = frame_source::Nanos::max();
        ft.quality = frame_source::TimeQuality::Measured;
        (void)mm.signal->read(ft, 0);
        ft.uncertainty = frame_source::Nanos::min();
        (void)mm.signal->read(ft, 0);
    }
    // Las horas imposibles no cambian el estado.
    CHECK(is_active(mm.signal->read(frame(100), 0)));
    CHECK(mm.signal->stats().received == 1);
    // Incertidumbre enorme con hora válida: acotada, no desborda.
    frame_source::FrameTime big = frame(100);
    big.uncertainty = frame_source::Nanos::max();
    (void)mm.signal->read(big, 0);
}

void test_random_messages()
{
    std::mt19937_64 rng(12345);
    auto clock = std::make_shared<ManualClock>();
    SignalParams p;
    p.history = milliseconds(500);
    auto mm = make_message_mount(p, clock);
    auto ml = make_message_laser(p, clock);
    for (int i = 0; i < 20000; ++i)
    {
        SignalMessage m;
        m.signal = static_cast<SignalId>(rng() % 3);
        m.active = rng() % 2;
        m.utc = at(static_cast<long long>(rng() % 20000) - 5000);
        m.seq = rng() % 50 == 0 ? std::numeric_limits<std::uint64_t>::max() - rng() % 3 : rng() % 1000;
        mm.sink->push(m);
        ml.sink->push(m);
        if (i % 7 == 0)
            mm.sink->push_malformed();
        if (i % 50 == 0)
            clock->advance(milliseconds(rng() % 700));
        (void)mm.signal->read(frame(static_cast<long long>(rng() % 15000), static_cast<long long>(rng() % 4000),
                                    static_cast<frame_source::TimeQuality>(rng() % 3)), rng());
        (void)ml.signal->read(no_time(), rng());
    }
    const SignalStats s = mm.signal->stats();
    CHECK(s.received + s.discarded >= 20000);
    mm.signal->reset();
    CHECK(mm.signal->stats().received == 0);
}

/// Parámetros absurdos: se sustituyen por los valores por defecto con aviso.
void test_bad_params()
{
    SignalParams p;
    p.link_timeout = milliseconds(-5);
    p.history = milliseconds(0);
    p.max_delay = milliseconds(-1);
    auto mm = make_message_mount(p, std::make_shared<ManualClock>());
    CHECK(mm.signal && mm.sink);
    CHECK(mm.signal->warnings().size() == 3);
    mm.sink->push(msg(kMount, true, 0, 1));
    CHECK(is_active(mm.signal->read(frame(0), 0)));
    // Sin reloj: usa el real.
    auto real = make_message_mount(SignalParams{}, nullptr);
    CHECK(real.signal != nullptr);
    CHECK(real.signal->read(no_time(), 0).status == tr::MountSignalStatus::Inactive);
}

/// push() desde un hilo del transporte mientras otro llama a read(): sin carreras.
void test_threads()
{
    auto mm = make_message_mount(SignalParams{}, nullptr);
    std::thread producer([&] {
        for (std::uint64_t i = 1; i <= 50000; ++i)
        {
            mm.sink->push(SignalMessage{kMount, i % 3 == 0, std::chrono::system_clock::now(), i});
            if (i % 1000 == 0)
                mm.sink->push_malformed();
        }
    });
    bool bad = false;
    for (int i = 0; i < 50000; ++i)
    {
        const MountReading r = mm.signal->read(frame(0, 1000), 0);
        if (r.status == tr::MountSignalStatus::NotConfigured)
            bad = true;
        (void)mm.signal->stats();
    }
    producer.join();
    CHECK(!bad);
    CHECK(mm.signal->stats().received > 0);
}

}   // namespace

int main()
{
    test_impossible_times();
    test_random_messages();
    test_bad_params();
    test_threads();
    std::puts("UT_MountSignalRobust: OK");
    return 0;
}
