// Asociación de la señal a los fotogramas, orden, duplicados, retraso y mensajes mal formados
// (senales_externas.md §3.4, §3.6 y §7).

// C++ INCLUDES
#include <cstdio>
#include <memory>

// PROJECT INCLUDES
#include "support.hpp"

using namespace ms_test;

namespace
{

constexpr auto kMount = SignalId::Mount;
constexpr auto kLaser = SignalId::LaserFiring;

/// Nivel: un mensaje perdido se corrige con el siguiente; gaps cuenta los que faltan.
void test_level_and_gaps()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = make_message_mount(SignalParams{}, clock);
    mm.sink->push(msg(kMount, false, 0, 1));
    mm.sink->push(msg(kMount, true, 100, 2));
    // seq 3 y 4 se pierden: el nivel se corrige con el 5.
    mm.sink->push(msg(kMount, false, 400, 5));
    CHECK(mm.signal->stats().gaps == 2 && mm.signal->stats().received == 3);
    CHECK(!is_active(mm.signal->read(frame(450), 0)));
    CHECK(is_active(mm.signal->read(frame(200), 0)));
}

/// Mensajes Active entre t=1000 y t=2000 ms; ventanas dentro, fuera y en el borde.
void test_window()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = make_message_mount(SignalParams{}, clock);
    mm.sink->push(msg(kMount, false, 0, 1));
    mm.sink->push(msg(kMount, true, 1000, 2));
    mm.sink->push(msg(kMount, false, 2000, 3));
    auto read = [&](long long utc, long long u) { return is_active(mm.signal->read(frame(utc, u), 0)); };
    CHECK(read(1500, 0));            // dentro
    CHECK(!read(500, 0));            // antes
    CHECK(!read(2500, 0));           // después
    CHECK(read(1000, 0));            // borde de inicio: el mensaje con hora ≤ t ya vale
    CHECK(!read(2000, 0));           // borde final: a las 2000 ya es Inactive
    CHECK(read(1999, 0));
    // Con incertidumbre: la ventana [utc − u, utc + u] toca el intervalo Active.
    CHECK(read(800, 200));           // utc + u = 1000: toca en el borde
    CHECK(!read(799, 200));          // 999: no llega
    CHECK(read(2200, 300));          // utc − u = 1900: aún Active en 1900..2000
    CHECK(!read(2300, 300));         // utc − u = 2000: ya Inactive
    CHECK(read(1500, 3000));         // ventana enorme (nombre de fichero, ±3 s)
    // Calidad Estimated sigue la misma regla; Unknown usa el último valor (Inactive, tras el mensaje de 2000).
    CHECK(is_active(mm.signal->read(frame(1500, 0, frame_source::TimeQuality::Estimated), 0)));
    CHECK(!is_active(mm.signal->read(frame(1500, 0, frame_source::TimeQuality::Unknown), 0)));
    // Una incertidumbre negativa se toma en valor absoluto y no rompe nada.
    CHECK(read(800, -200));
}

/// Sin hora (regla 3): el último valor recibido en el momento de la lectura.
void test_no_time()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = make_message_mount(SignalParams{}, clock);
    CHECK(!is_active(mm.signal->read(no_time(), 0)));
    mm.sink->push(msg(kMount, true, 0, 1));
    CHECK(is_active(mm.signal->read(no_time(), 0)));
    clock->advance(milliseconds(100));
    mm.sink->push(msg(kMount, false, 100, 2));
    CHECK(!is_active(mm.signal->read(no_time(), 0)));
    frame_source::FrameTime without_value;   // Measured pero sin utc
    without_value.quality = frame_source::TimeQuality::Measured;
    CHECK(!is_active(mm.signal->read(without_value, 0)));
}

/// Un tramo sin mensajes conserva el último valor mientras no haya corte (regla 4).
void test_last_value_is_kept()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = make_message_mount(SignalParams{}, clock);
    mm.sink->push(msg(kMount, true, 0, 1));
    clock->advance(milliseconds(500));
    CHECK(is_active(mm.signal->read(frame(450, 50), 0)));
}

void test_order_and_duplicates()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = make_message_mount(SignalParams{}, clock);
    mm.sink->push(msg(kMount, true, 1000, 10));
    mm.sink->push(msg(kMount, true, 1000, 10));    // duplicado
    mm.sink->push(msg(kMount, false, 900, 9));     // seq y hora hacia atrás: fuera de orden
    mm.sink->push(msg(kMount, false, 900, 11));    // seq nueva pero hora anterior: se descarta (regla 6)
    SignalStats s = mm.signal->stats();
    CHECK(s.received == 1 && s.duplicated == 1 && s.out_of_order == 2 && s.discarded == 3);
    CHECK(is_active(mm.signal->read(frame(1100), 0)));   // el estado no retrocede
    // Reinicio del emisor: seq retrocede y la hora avanza → se acepta (§3.6).
    mm.sink->push(msg(kMount, false, 1200, 1));
    CHECK(!is_active(mm.signal->read(frame(1300), 0)));
    CHECK(mm.signal->stats().received == 2 && mm.signal->stats().gaps == 0);
    // A igual hora gana el último mensaje.
    mm.sink->push(msg(kMount, true, 1200, 2));
    CHECK(is_active(mm.signal->read(frame(1300), 0)));
}

void test_late()
{
    auto clock = std::make_shared<ManualClock>();
    SignalParams p;
    p.max_delay = milliseconds(250);
    auto mm = make_message_mount(p, clock);
    clock->advance(milliseconds(1000));
    mm.sink->push(msg(kMount, true, 900, 1));    // retraso 100 ms: a tiempo
    CHECK(mm.signal->stats().late == 0);
    clock->advance(milliseconds(100));
    mm.sink->push(msg(kMount, false, 1000, 2));  // retraso 100 ms
    clock->advance(milliseconds(500));
    mm.sink->push(msg(kMount, true, 1200, 3));   // retraso 400 ms > 250: tardío, pero se aplica
    CHECK(mm.signal->stats().late == 1 && mm.signal->stats().received == 3);
    CHECK(is_active(mm.signal->read(frame(1300), 0)));
    CHECK(!mm.signal->warnings().empty());
}

void test_malformed_and_unknown()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = make_message_mount(SignalParams{}, clock);
    mm.sink->push(msg(kMount, true, 0, 1));
    mm.sink->push_malformed();
    mm.sink->push(SignalMessage{static_cast<SignalId>(77), false, at(10), 2});   // señal desconocida
    mm.sink->push(msg(kLaser, false, 20, 3));                                    // de otra señal
    CHECK(is_active(mm.signal->read(frame(30), 0)));                             // no cambian el estado
    CHECK(mm.signal->stats().discarded == 3 && mm.signal->stats().received == 1);
}

/// Historial acotado: con mensajes durante mucho más que `history`, el estado sigue siendo correcto.
void test_history_prune()
{
    auto clock = std::make_shared<ManualClock>();
    SignalParams p;
    p.history = milliseconds(1000);
    auto mm = make_message_mount(p, clock);
    for (std::uint64_t i = 0; i < 200; ++i)
    {
        clock->advance(milliseconds(100));
        mm.sink->push(msg(kMount, i % 4 < 2, static_cast<long long>(i) * 100 + 100, i + 1));   // alterna cada 200 ms
    }
    // Último mensaje i = 199 (199 % 4 = 3 → Inactive), a t = 20000.
    CHECK(!is_active(mm.signal->read(frame(20000), 0)));
    CHECK(is_active(mm.signal->read(frame(19800), 0)));    // i = 197 → 197 % 4 = 1 → Active
    CHECK(is_active(mm.signal->read(frame(19300, 0), 0)) == (((19300 - 100) / 100) % 4 < 2));
}

/// laser_firing: mismas reglas de ventana y sin tocar nada más.
void test_laser_window()
{
    auto clock = std::make_shared<ManualClock>();
    auto ml = make_message_laser(SignalParams{}, clock);
    ml.sink->push(msg(kLaser, false, 0, 1));
    ml.sink->push(msg(kLaser, true, 1000, 2));
    ml.sink->push(msg(kLaser, false, 2000, 3));
    CHECK(ml.signal->read(frame(1500), 0) == tr::LaserFiringStatus::Active);
    CHECK(ml.signal->read(frame(800, 200), 0) == tr::LaserFiringStatus::Active);
    CHECK(ml.signal->read(frame(799, 200), 0) == tr::LaserFiringStatus::Inactive);
    CHECK(ml.signal->read(no_time(), 0) == tr::LaserFiringStatus::Inactive);
}

/// Punto 5: la ventana no se estrecha al pasar la incertidumbre a la precisión del reloj del sistema. Con una
/// incertidumbre de medio tic + 1 ns, el redondeo por truncamiento la dejaba en 0 y perdía un mensaje que cae en el
/// borde (con relojes de 1 ns el caso no distingue y solo comprueba que no se rompe).
void test_window_rounds_outwards()
{
    using Dur = SysTime::duration;
    const auto tick = std::chrono::duration_cast<frame_source::Nanos>(Dur(1));
    const frame_source::Nanos u = tick / 2 + frame_source::Nanos(1);
    const SysTime frame_utc = at(1000);

    {   // Active justo después del fotograma (un tic): cae dentro del borde superior redondeado hacia arriba.
        auto mm = make_message_mount(SignalParams{}, std::make_shared<ManualClock>());
        mm.sink->push(msg(kMount, false, 0, 1));
        mm.sink->push(SignalMessage{kMount, true, frame_utc + Dur(1), 2});
        frame_source::FrameTime ft;
        ft.utc = frame_utc;
        ft.uncertainty = u;
        ft.quality = frame_source::TimeQuality::Measured;
        CHECK(is_active(mm.signal->read(ft, 0)));
    }
}

}   // namespace

int main()
{
    test_level_and_gaps();
    test_window();
    test_no_time();
    test_last_value_is_kept();
    test_order_and_duplicates();
    test_late();
    test_malformed_and_unknown();
    test_history_prune();
    test_laser_window();
    test_window_rounds_outwards();
    std::puts("UT_MountSignalWindow: OK");
    return 0;
}
