// Corte del enlace con reloj simulado, señal sin configurar y laser_firing (senales_externas.md §3.3, §4, §7).

// C++ INCLUDES
#include <cstdio>
#include <memory>
#include <type_traits>

// PROJECT INCLUDES
#include "support.hpp"

using namespace ms_test;

namespace
{

constexpr auto kMount = SignalId::Mount;

void test_unconfigured()
{
    auto m = make_unconfigured_mount();
    CHECK(m != nullptr);
    for (int i = 0; i < 3; ++i)
    {
        const MountReading r = m->read(frame(i * 250, 450), i);
        CHECK(r.status == tr::MountSignalStatus::NotConfigured && !r.link_lost);
    }
    CHECK(m->read(no_time(), 0).status == tr::MountSignalStatus::NotConfigured);
    auto l = make_unconfigured_laser();
    CHECK(l->read(frame(0), 0) == tr::LaserFiringStatus::NotConfigured);
}

/// Dentro y fuera de mount_link_timeout (1 s), con el último valor Active.
void test_link_timeout_active()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = make_message_mount(SignalParams{}, clock);
    CHECK(mm.signal && mm.sink);
    mm.sink->push(msg(kMount, true, 0, 1));

    clock->advance(milliseconds(999));   // timeout − ε: se conserva el último valor
    MountReading r = mm.signal->read(no_time(), 0);
    CHECK(is_active(r) && !r.link_lost);
    clock->advance(milliseconds(1));     // exactamente el timeout: todavía no lo supera
    r = mm.signal->read(no_time(), 0);
    CHECK(is_active(r) && !r.link_lost);
    clock->advance(milliseconds(1));     // timeout + ε: Inactive + link_lost (fila 21 de estados.md)
    r = mm.signal->read(no_time(), 0);
    CHECK(r.status == tr::MountSignalStatus::Inactive && r.link_lost);
    // También con un fotograma con hora, aunque la señal fuese Active en su ventana.
    r = mm.signal->read(frame(0, 100), 0);
    CHECK(r.status == tr::MountSignalStatus::Inactive && r.link_lost);

    // Un mensaje válido restaura el enlace y el valor que trae.
    mm.sink->push(msg(kMount, true, 1001, 2));
    r = mm.signal->read(frame(1001), 0);
    CHECK(is_active(r) && !r.link_lost);
}

void test_link_timeout_inactive_and_params()
{
    auto clock = std::make_shared<ManualClock>();
    SignalParams p;
    p.link_timeout = milliseconds(300);
    auto mm = make_message_mount(p, clock);
    mm.sink->push(msg(kMount, false, 0, 1));
    clock->advance(milliseconds(299));
    CHECK(mm.signal->read(no_time(), 0).status == tr::MountSignalStatus::Inactive);
    CHECK(!mm.signal->read(no_time(), 0).link_lost);
    clock->advance(milliseconds(2));
    CHECK(mm.signal->read(no_time(), 0).link_lost);
    // El latido repetido (mismo valor, seq +1) mantiene el enlace vivo indefinidamente.
    for (std::uint64_t s = 2; s < 40; ++s)
    {
        clock->advance(milliseconds(100));
        mm.sink->push(msg(kMount, false, 400 + static_cast<long long>(s) * 100, s));
        CHECK(!mm.signal->read(no_time(), 0).link_lost);
    }
}

/// Antes del primer mensaje: Inactive; si nunca llega ninguno, tras el timeout se marca el corte (SUPUESTO).
void test_never_connected()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = make_message_mount(SignalParams{}, clock);
    MountReading r = mm.signal->read(frame(0, 100), 0);
    CHECK(r.status == tr::MountSignalStatus::Inactive && !r.link_lost);
    clock->advance(milliseconds(1001));
    CHECK(mm.signal->read(frame(0, 100), 0).link_lost);
    // reset() rearma el temporizador.
    mm.signal->reset();
    CHECK(!mm.signal->read(frame(0, 100), 0).link_lost);
}

/// Los mensajes que no son válidos no cuentan como llegada para el temporizador (§3.6).
void test_invalid_messages_do_not_feed_the_link()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = make_message_mount(SignalParams{}, clock);
    mm.sink->push(msg(kMount, true, 0, 1));
    for (int i = 0; i < 12; ++i)
    {
        clock->advance(milliseconds(100));
        mm.sink->push_malformed();
        mm.sink->push(msg(SignalId::LaserFiring, true, i * 100 + 100, 100 + i));   // señal ajena
    }
    const MountReading r = mm.signal->read(no_time(), 0);
    CHECK(r.status == tr::MountSignalStatus::Inactive && r.link_lost);
    CHECK(mm.signal->stats().discarded == 24 && mm.signal->stats().received == 1);
}

/// La lectura se pasa tal cual a StepInput (estados.md §11): el campo existe y se rellena con los dos valores.
void test_step_input_mapping()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = make_message_mount(SignalParams{}, clock);
    mm.sink->push(msg(kMount, true, 0, 1));
    tr::StepInput in;
    MountReading r = mm.signal->read(frame(0), 0);
    in.mount = r.status;
    in.mount_link_lost = r.link_lost;
    CHECK(in.mount == tr::MountSignalStatus::Active && !in.mount_link_lost);
    clock->advance(milliseconds(1500));
    r = mm.signal->read(frame(0), 0);
    in.mount = r.status;
    in.mount_link_lost = r.link_lost;
    CHECK(in.mount == tr::MountSignalStatus::Inactive && in.mount_link_lost);
}

/// laser_firing: mismas reglas de tiempo; un corte da «no disparando» sin ningún indicador (§4).
void test_laser_link()
{
    auto clock = std::make_shared<ManualClock>();
    auto ml = make_message_laser(SignalParams{}, clock);
    ml.sink->push(msg(SignalId::LaserFiring, true, 0, 1));
    clock->advance(milliseconds(999));
    CHECK(ml.signal->read(frame(0), 0) == tr::LaserFiringStatus::Active);
    clock->advance(milliseconds(2));
    CHECK(ml.signal->read(frame(0), 0) == tr::LaserFiringStatus::Inactive);
    // Sin indicador de corte: read() devuelve solo el estado (no hay link_lost que consultar).
    static_assert(std::is_same_v<decltype(ml.signal->read(frame(0), 0)), tr::LaserFiringStatus>);
    ml.sink->push(msg(SignalId::LaserFiring, true, 1001, 2));
    CHECK(ml.signal->read(frame(1001), 0) == tr::LaserFiringStatus::Active);
}

/// Las dos señales son independientes: la montura activa no activa el láser ni al revés; cada sink rechaza la ajena.
void test_independent_signals()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = make_message_mount(SignalParams{}, clock);
    auto ml = make_message_laser(SignalParams{}, clock);
    mm.sink->push(msg(kMount, true, 0, 1));
    ml.sink->push(msg(SignalId::LaserFiring, false, 0, 1));
    CHECK(is_active(mm.signal->read(frame(0), 0)));
    CHECK(ml.signal->read(frame(0), 0) == tr::LaserFiringStatus::Inactive);
    mm.sink->push(msg(SignalId::LaserFiring, true, 10, 2));   // ajena
    CHECK(mm.signal->stats().discarded == 1);
    // El corte de la montura no afecta al láser y viceversa: solo una recibe mensajes.
    clock->advance(milliseconds(500));
    ml.sink->push(msg(SignalId::LaserFiring, true, 500, 2));
    clock->advance(milliseconds(600));
    CHECK(mm.signal->read(no_time(), 0).link_lost);
    CHECK(ml.signal->read(no_time(), 0) == tr::LaserFiringStatus::Active);
}

}   // namespace

int main()
{
    test_unconfigured();
    test_link_timeout_active();
    test_link_timeout_inactive_and_params();
    test_never_connected();
    test_invalid_messages_do_not_feed_the_link();
    test_step_input_mapping();
    test_laser_link();
    test_independent_signals();
    std::puts("UT_MountSignalLink: OK");
    return 0;
}
