// Robustez (estados.md §13, tests 10 y 11): ninguna secuencia de entradas lanza, incluidos valores no finitos, índices
// raros y reinicios; solo ocurren transiciones de la tabla de §8; se cumplen I1 a I6 y los contadores no son negativos.

// C++ INCLUDES
#include <chrono>
#include <cstdio>
#include <limits>

// PROJECT INCLUDES
#include "support.hpp"

using namespace tt;

namespace
{

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

/// Test 10: cada evento anómalo se inyecta en cada estado. Se envuelve en try/catch y falla si escapa una excepción.
void test_fault_injection()
{
    const TrackState states[] = {TrackState::Searching, TrackState::Tracking, TrackState::Unstable, TrackState::Lost};
    std::vector<StepInput> events;
    auto base = [] { return make_input(Opt{}, 0); };
    {
        StepInput e = base(); e.candidate->x_px = kNaN; events.push_back(e);            // centroide NaN
        e = base(); e.candidate->y_px = kInf; events.push_back(e);                      // centroide infinito
        e = base(); e.candidate->deviation.dx_px = kNaN; events.push_back(e);           // desvío NaN
        e = base(); e.candidate->deviation.dy_px = -kInf; events.push_back(e);
        e = base(); e.candidate->deviation.sky->dEl_arcsec = kNaN; events.push_back(e);   // cielo NaN: se descarta, quedan píxeles
        e = base(); e.candidate->deviation.sky->dAz_arcsec = kInf; events.push_back(e);
        e = base(); e.scale_arcsec_per_px = kNaN; events.push_back(e);                  // escala no utilizable
        e = base(); e.scale_arcsec_per_px = 0.0; events.push_back(e);
        e = base(); e.scale_arcsec_per_px = -2.0; events.push_back(e);
        e = base(); e.scale_arcsec_per_px = kInf; events.push_back(e);
        e = base(); e.candidate.reset(); events.push_back(e);                           // lista de detecciones vacía
        e = base(); e.read = ReadStatus::Corrupt; events.push_back(e);                  // candidata con Corrupt: se ignora
        e = base(); e.read = ReadStatus::Timeout; events.push_back(e);
        e = base(); e.read = ReadStatus::EndOfSource; events.push_back(e);
        e = base(); e.read = ReadStatus::Fatal; events.push_back(e);
        e = base(); e.mount = MountSignalStatus::Active; events.push_back(e);
        e = base(); e.mount = MountSignalStatus::Active; e.mount_link_lost = true; events.push_back(e);
        e = base(); e.mount_link_lost = true; events.push_back(e);
        e = base(); e.series_inconsistent = true; events.push_back(e);
        e = base(); e.blur_flag = e.global_change_flag = true; events.push_back(e);
        e = base(); e.calibration = cal::CalibrationState::Missing; events.push_back(e);
        e = base(); e.calibration = cal::CalibrationState::Mismatch; events.push_back(e);
        e = base(); e.calibration = cal::CalibrationState::ReferenceUnusable; events.push_back(e);
        e = base(); e.candidate->deviation.sky->daz_reason = cal::DazReason::ElevationUnavailable;
        e.candidate->deviation.sky->dAz_arcsec.reset(); events.push_back(e);            // elevación NaN
        e = base(); e.reset = ResetReason::GeometryChange; events.push_back(e);
        e = base(); e.index = 0; events.push_back(e);                                   // índice que retrocede
        e = base(); e.index = std::numeric_limits<std::uint64_t>::max(); events.push_back(e);
        e = base(); e.time = frame_source::FrameTime{}; events.push_back(e);            // hora Unknown
    }
    int steps = 0;
    for (const TrackState st : states)
    {
        for (const StepInput& ev : events)
        {
            Rig r = make(st);
            StepInput in = ev;
            if (in.index == 0 && ev.read == ReadStatus::Ok && ev.candidate) in.index = 0;   // el índice cero también es una entrada
            else if (in.index == 0) in.index = r.index + 1;
            try
            {
                r.go_raw(in);
                // Y la máquina sigue viva después del evento.
                for (int i = 0; i < 6; ++i) r.go(i % 2 ? Opt{} : none());
            }
            catch (...)
            {
                std::fprintf(stderr, "escapó una excepción\n");
                CHECK(false);
            }
            ++steps;
        }
    }
    CHECK(steps == 4 * static_cast<int>(events.size()));

    // Valores no finitos: nunca llegan a la salida y equivalen a «sin candidata».
    Rig n = make(TrackState::Tracking);
    StepInput nan_in = make_input(Opt{}, n.index + 1);
    nan_in.candidate->x_px = kNaN;
    const StepResult r = n.go_raw(nan_in);
    CHECK(r.counters.miss_count == 1 && r.vector->freshness == Freshness::Held && r.vector->centroid_x_px == 100.0);
    // Un cielo con NaN no se publica: el vector queda en píxeles (I6).
    Rig s = make(TrackState::Searching);
    StepInput sky_in = make_input(Opt{}, s.index + 1);
    sky_in.candidate->deviation.sky->dEl_arcsec = kNaN;
    s.go_raw(sky_in);
    sky_in.index++;
    s.go_raw(sky_in);
    sky_in.index++;
    const StepResult r2 = s.go_raw(sky_in);
    CHECK(r2.state == TrackState::Tracking && !r2.vector->deviation.sky);
}

/// Generador congruencial para la prueba aleatoria: la semilla se imprime y es fija.
struct Rng
{
    std::uint64_t s;
    std::uint32_t next()
    {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<std::uint32_t>(s >> 33);
    }
    bool chance(unsigned per_mille) { return next() % 1000 < per_mille; }
};

/// Test 11: secuencias al azar con semilla fija. ≥ 10^6 pasos; en cada uno, invariantes y transiciones válidas.
void test_random(std::uint64_t seed, int steps)
{
    std::printf("semilla = %llu, pasos = %d\n", static_cast<unsigned long long>(seed), steps);
    Rng rng{seed};
    Rig r(test_params());
    std::uint64_t index = 100;
    // Rachas: la señal y el emborronamiento duran varios fotogramas, como en la realidad.
    bool active = false, blur = false;
    int seen[4][4] = {};
    int lost_causes[5] = {};
    for (int i = 0; i < steps; ++i)
    {
        StepInput in = make_input(Opt{}, 0);
        if (rng.chance(5)) active = !active;
        if (rng.chance(20)) blur = !blur;
        in.mount = active ? MountSignalStatus::Active : (rng.chance(500) ? MountSignalStatus::Inactive : MountSignalStatus::NotConfigured);
        in.blur_flag = blur;
        in.global_change_flag = rng.chance(10);
        in.series_inconsistent = rng.chance(10);
        in.mount_link_lost = rng.chance(8);
        const unsigned k = rng.next() % 1000;
        if (k < 40) in.read = ReadStatus::Corrupt;
        else if (k < 70) in.read = ReadStatus::Timeout;
        else if (rng.next() % 4000 == 0) in.read = rng.chance(500) ? ReadStatus::EndOfSource : ReadStatus::Fatal;
        double x = 100.0 + static_cast<double>(rng.next() % 12), y = 100.0 + static_cast<double>(rng.next() % 12);
        if (rng.chance(15)) x += 80.0;                       // salto
        if (rng.chance(5)) x = kNaN;
        if (rng.chance(3)) y = kInf;
        if (rng.chance(120) || in.read != ReadStatus::Ok) in.candidate.reset();   // sin candidata (o con lectura fallida)
        else
        {
            in.candidate = Candidate{x, y, make_deviation(std::isfinite(x) ? x : 0.0, std::isfinite(y) ? y : 0.0, rng.chance(100))};
            if (rng.chance(5)) in.candidate->deviation.sky->dEl_arcsec = kNaN;
        }
        if (rng.chance(300)) in.scale_arcsec_per_px.reset();
        else if (rng.chance(20)) in.scale_arcsec_per_px = kNaN;
        else in.scale_arcsec_per_px = 1.0;
        const std::uint64_t step = rng.chance(100) ? 1 + rng.next() % 6 : 1;
        index += rng.chance(2) ? 0 : step;                  // de vez en cuando el índice no avanza
        in.index = index;
        if (rng.chance(4)) in.reset = static_cast<ResetReason>(rng.next() % 4);
        if (rng.chance(1)) index += (std::uint64_t{1} << 33);   // hueco enorme
        try
        {
            r.go_raw(in);
        }
        catch (...)
        {
            CHECK(false);
        }
        if (r.last.transition && !r.last.transition->reset)
        {
            ++seen[static_cast<int>(r.last.transition->from)][static_cast<int>(r.last.transition->to)];
            if (r.last.state == TrackState::Lost) ++lost_causes[static_cast<int>(r.last.lost_cause)];
        }
        if (rng.chance(1)) r.machine.rebind(make_deviation(static_cast<double>(rng.next() % 200), 100.0)), r.inv.mark_rebound();
    }
    // La prueba es útil solo si recorre de verdad todas las transiciones de la tabla y todas las causas de Lost.
    constexpr int S = 0, T = 1, U = 2, L = 3;
    CHECK(seen[S][T] > 0 && seen[T][U] > 0 && seen[T][L] > 0 && seen[U][T] > 0 && seen[U][L] > 0 && seen[L][T] > 0);
    // NoImage y SeriesInconsistent necesitan N fallos seguidos del mismo tipo: se cubren en UT_TrackingTransitions.
    CHECK(lost_causes[static_cast<int>(LostCause::TargetNotFound)] > 0 && lost_causes[static_cast<int>(LostCause::UnstableTimeout)] > 0);
    std::printf("transiciones: S>T %d, T>U %d, T>L %d, U>T %d, U>L %d, L>T %d\n", seen[S][T], seen[T][U], seen[T][L], seen[U][T],
                seen[U][L], seen[L][T]);
}

/// Coste por paso de la máquina sola (sin comprobar invariantes). No falla: se imprime para docs/experimentos/.
void test_cost()
{
    TrackingMachine machine(Mode::Stars, test_params());
    constexpr int kSteps = 1'000'000;
    std::uint64_t index = 0;
    double sink = 0.0;   // evita que el optimizador elimine el bucle
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kSteps; ++i)
    {
        Opt o;
        o.blur = i % 50 == 7;
        o.cand = i % 97 != 3;
        o.mount = i % 400 >= 300 ? MountSignalStatus::Active : MountSignalStatus::Inactive;
        const StepResult r = machine.step(make_input(o, ++index));
        sink += r.counters.confirm_count;
    }
    const auto dt = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    std::printf("coste: %.0f ns por paso (incluye construir la entrada; sink = %g)\n", dt / kSteps, sink);
}

}   // namespace

int main()
{
    test_fault_injection();
    test_random(20261224ULL, 1'000'000);
    test_cost();
    std::puts("UT_TrackingRobust: OK");
    return 0;
}
