// Integración de la máquina con la señal de montura simulada (senales_externas.md §7, filas 19 y 21; estados.md §13,
// test 4): señal activa → Unstable con MountSignal; desactivación → holdoff con Settling y luego S estables; corte del
// enlace de más de mount_link_timeout mientras estaba activa → equivale a la desactivación. Reloj inyectado, sin red.

// C++ INCLUDES
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

// PROJECT INCLUDES
#include "degoras/mount_signal/mount_signal.hpp"
#include "support.hpp"

using namespace tt;
namespace ms = degoras::mount_signal;
using std::chrono::milliseconds;
using SysTime = std::chrono::system_clock::time_point;

namespace
{

/// 2026-10-28T19:18:00Z, como en los tests de mount_signal.
SysTime t0() { return SysTime(std::chrono::duration_cast<SysTime::duration>(std::chrono::seconds(1793215080))); }
SysTime at(long long ms_) { return t0() + std::chrono::duration_cast<SysTime::duration>(milliseconds(ms_)); }

class ManualClock final : public ms::Clock
{
public:
    std::chrono::steady_clock::time_point now() const noexcept override { return steady_; }
    SysTime utc_now() const noexcept override { return t0() + std::chrono::duration_cast<SysTime::duration>(elapsed_); }
    void advance(milliseconds d) { steady_ += d; elapsed_ += d; }

private:
    std::chrono::steady_clock::time_point steady_{std::chrono::steady_clock::time_point(std::chrono::seconds(1000))};
    milliseconds elapsed_{0};
};

frame_source::FrameTime frame_time(long long utc_ms)
{
    frame_source::FrameTime t;
    t.utc = at(utc_ms);
    t.quality = frame_source::TimeQuality::Measured;
    return t;
}

constexpr long long kPeriodMs = 250;   // un fotograma cada 250 ms (§3 del contexto: 0,24–0,285 s)

/// Qué estado y transiciones hay en cada fotograma k.
struct Trace
{
    std::vector<StepResult> r;
    int first(TrackState s, int from = 0) const
    {
        for (int k = from; k < static_cast<int>(r.size()); ++k)
            if (r[static_cast<std::size_t>(k)].transition && r[static_cast<std::size_t>(k)].transition->to == s) return k;
        return -1;
    }
};

/// Un paso por fotograma: lee la señal con la hora del fotograma y se la pasa a la máquina, tal como hará el pipeline.
StepResult drive(Rig& rig, ms::MountSignal& mount, int k)
{
    const frame_source::FrameTime t = frame_time(k * kPeriodMs);
    const ms::MountReading reading = mount.read(t, static_cast<std::uint64_t>(k));
    Opt o;
    o.mount = reading.status;
    o.link_lost = reading.link_lost;
    o.time = t;
    rig.index = static_cast<std::uint64_t>(k) - 1;   // el índice del paso es el del fotograma
    return rig.go(o);
}

/// Señal por mensajes con latido: cada fotograma llega un mensaje con el valor vigente, salvo que se corte el enlace.
void test_message_mount_deactivation_row19()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = ms::make_message_mount(ms::SignalParams{}, clock);
    Rig rig;
    Trace tr;
    std::uint64_t seq = 0;
    for (int k = 0; k < 40; ++k)
    {
        clock->advance(milliseconds(kPeriodMs));
        const bool active = k >= 10 && k < 15;   // la montura se mueve en los fotogramas 10 a 14
        mm.sink->push(ms::SignalMessage{ms::SignalId::Mount, active, at(k * kPeriodMs), ++seq});
        tr.r.push_back(drive(rig, *mm.signal, k));
    }
    CHECK(tr.first(TrackState::Tracking) == 2);            // M = 3
    CHECK(tr.first(TrackState::Unstable) == 10);           // señal activa → Unstable de inmediato
    for (int k = 10; k < 15; ++k)
        CHECK(tr.r[static_cast<std::size_t>(k)].state == TrackState::Unstable && tr.r[static_cast<std::size_t>(k)].unstable_causes == kSignal);
    // Fila 19: el fotograma 15 es el primero con la señal inactiva: Settling con holdoff 2 (15, 16 y 17 no cuentan como
    // estables), y luego S = 3 estables (18, 19 y 20).
    CHECK(tr.r[15].unstable_causes == kSettling && tr.r[15].counters.holdoff_remaining == 2);
    CHECK(tr.r[16].unstable_causes == kSettling && tr.r[16].counters.holdoff_remaining == 1);
    CHECK(tr.r[17].unstable_causes == kSettling && tr.r[17].counters.holdoff_remaining == 0 && tr.r[17].counters.stable_count == 0);
    CHECK(tr.r[19].counters.stable_count == 2 && tr.r[19].state == TrackState::Unstable);
    CHECK(tr.first(TrackState::Tracking, 3) == 20);
    CHECK(tr.r[20].vector->freshness == Freshness::Fresh);
    // Con la señal activa nunca hubo un vector Fresh (I5, comprobado además en cada paso por el Rig).
    for (int k = 10; k < 15; ++k) CHECK(tr.r[static_cast<std::size_t>(k)].vector->freshness == Freshness::Held);
    for (const auto& r : tr.r) CHECK(!r.mount_link_lost);
}

/// Fila 21: el enlace se corta mientras la señal estaba activa. Hasta mount_link_timeout (1 s) se conserva el valor
/// activo; más allá, Inactive + link_lost, que equivale a la desactivación.
void test_message_mount_link_cut_row21()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = ms::make_message_mount(ms::SignalParams{}, clock);
    Rig rig;
    Trace tr;
    std::uint64_t seq = 0;
    for (int k = 0; k < 40; ++k)
    {
        clock->advance(milliseconds(kPeriodMs));
        if (k <= 10)   // el último mensaje llega con el fotograma 10 (activo); después, el enlace calla
            mm.sink->push(ms::SignalMessage{ms::SignalId::Mount, k >= 10, at(k * kPeriodMs), ++seq});
        tr.r.push_back(drive(rig, *mm.signal, k));
    }
    CHECK(tr.first(TrackState::Unstable) == 10);
    // Hasta el timeout (fotogramas 11 a 14: 250, 500, 750 y 1000 ms sin mensajes) se conserva el último valor: Active.
    for (int k = 10; k <= 14; ++k)
    {
        const StepResult& r = tr.r[static_cast<std::size_t>(k)];
        CHECK(r.state == TrackState::Unstable && r.unstable_causes == kSignal && !r.mount_link_lost);
    }
    // En el 15 (1250 ms) se supera el plazo: inactiva y marcada; es la desactivación de la fila 19 (Settling, holdoff 2).
    CHECK(tr.r[15].mount_link_lost && tr.r[15].unstable_causes == kSettling && tr.r[15].counters.holdoff_remaining == 2);
    CHECK(tr.r[16].counters.holdoff_remaining == 1 && tr.r[17].counters.holdoff_remaining == 0);
    CHECK(tr.r[19].counters.stable_count == 2);
    CHECK(tr.first(TrackState::Tracking, 3) == 20);
    // El corte sigue marcado mientras no lleguen mensajes, aunque ya esté en Tracking; el corte no es causa de Unstable.
    for (int k = 15; k < 40; ++k) CHECK(tr.r[static_cast<std::size_t>(k)].mount_link_lost);
    CHECK(tr.r[39].state == TrackState::Tracking);
    // Un corte de microsegundos, dentro del plazo, no interrumpe nada: los latidos siguen y el estado no se altera.
}

void test_message_mount_short_cut_does_not_interrupt()
{
    auto clock = std::make_shared<ManualClock>();
    auto mm = ms::make_message_mount(ms::SignalParams{}, clock);
    Rig rig;
    std::uint64_t seq = 0;
    for (int k = 0; k < 30; ++k)
    {
        clock->advance(milliseconds(kPeriodMs));
        if (k % 3 != 1)   // faltan 1 de cada 3 latidos: cortes de 500 ms, por debajo del plazo
            mm.sink->push(ms::SignalMessage{ms::SignalId::Mount, false, at(k * kPeriodMs), ++seq});
        const StepResult r = drive(rig, *mm.signal, k);
        CHECK(!r.mount_link_lost);
        if (k >= 2) CHECK(r.state == TrackState::Tracking && r.vector->freshness == Freshness::Fresh);
    }
}

class TempFile
{
public:
    explicit TempFile(const std::string& content)
    {
        path_ = std::filesystem::temp_directory_path() / "degoras_core_tracking_script.txt";
        std::ofstream(path_, std::ios::binary) << content;
    }
    ~TempFile()
    {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
    }
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

/// Señal por guion con link_down: el corte se mide sobre la hora del fotograma (§6b).
void test_scripted_mount_rows19_21()
{
    // Frames cada 250 ms desde 19:18:00. Activa en el 10 (02,500) y se cae el enlace desde el 11 (02,750);
    // más de 1 s después (> 03,750) se da por perdido. El enlace vuelve en el 30 (07,500).
    TempFile f("# señal, hora UTC, valor\n"
               "mount, 2026-10-28T19:18:02.500Z, active\n"
               "mount, 2026-10-28T19:18:02.750Z, link_down\n"
               "mount, 2026-10-28T19:18:07.500Z, link_up\n"
               "mount, 2026-10-28T19:18:07.500Z, inactive\n");
    auto mount = ms::make_scripted_mount(f.path());
    CHECK(mount != nullptr);
    Rig rig;
    Trace tr;
    for (int k = 0; k < 40; ++k) tr.r.push_back(drive(rig, *mount, k));
    CHECK(tr.first(TrackState::Unstable) == 10);
    for (int k = 10; k <= 15; ++k)   // hasta 1,0 s de corte inclusive se conserva Active
        CHECK(tr.r[static_cast<std::size_t>(k)].unstable_causes == kSignal && !tr.r[static_cast<std::size_t>(k)].mount_link_lost);
    CHECK(tr.r[16].mount_link_lost && tr.r[16].unstable_causes == kSettling);    // 4,000 s: 1,25 s de corte
    CHECK(tr.first(TrackState::Tracking, 3) == 21);                              // holdoff 16, 17, 18 → estables 19, 20, 21
    CHECK(tr.r[29].mount_link_lost && tr.r[30].state == TrackState::Tracking && !tr.r[30].mount_link_lost);
}

/// Señal no configurada: se trata como inactiva (fila 20) y nunca cambia nada.
void test_unconfigured_mount()
{
    auto mount = ms::make_unconfigured_mount();
    Rig rig;
    for (int k = 0; k < 20; ++k)
    {
        const StepResult r = drive(rig, *mount, k);
        CHECK(!r.mount_link_lost);
        if (k >= 2) CHECK(r.state == TrackState::Tracking);
    }
}

/// laser_firing es solo informativa: la máquina no la recibe y el estado del objetivo no puede depender de ella.
void test_laser_firing_is_informative()
{
    auto laser = ms::make_manual_laser();
    laser.control->set_active(true);
    Rig a, b;
    for (int k = 0; k < 10; ++k)
    {
        (void)laser.signal->read(frame_time(k * kPeriodMs), static_cast<std::uint64_t>(k));
        a.go();
        b.go();
        CHECK(a.last.state == b.last.state && a.last.counters.confirm_count == b.last.counters.confirm_count);
    }
}

}   // namespace

int main()
{
    test_message_mount_deactivation_row19();
    test_message_mount_link_cut_row21();
    test_message_mount_short_cut_does_not_interrupt();
    test_scripted_mount_rows19_21();
    test_unconfigured_mount();
    test_laser_firing_is_informative();
    std::puts("IT_TrackingMountSignal: OK");
    return 0;
}
