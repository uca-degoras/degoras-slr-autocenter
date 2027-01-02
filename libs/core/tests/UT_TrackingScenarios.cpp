// Escenarios de estados.md §13 que no necesitan imágenes ni el pipeline: índices exactos (test 1), inestabilidad (5),
// reinicios (7), parámetros por modo, sesión (9), determinismo (12) y vector retenido sin caducidad (15).

// C++ INCLUDES
#include <chrono>
#include <cstdio>
#include <vector>

// PROJECT INCLUDES
#include "support.hpp"

using namespace tt;

namespace
{

constexpr auto S = TrackState::Searching;
constexpr auto T = TrackState::Tracking;
constexpr auto U = TrackState::Unstable;
constexpr auto L = TrackState::Lost;

Opt blurred() { Opt o; o.blur = true; return o; }
/// Ok sin candidata con emborronamiento (fila 3b).
Opt blurred_none() { Opt o = none(); o.blur = true; return o; }

/// Test 1: objetivo presente → ausente → presente, con el índice exacto de cada transición para M, N y S dados.
void test_exact_indices()
{
    for (const int m : {1, 2, 3, 5})
    {
        for (const int n : {1, 2, 4, 10})
        {
            Params p = test_params();
            p.confirm_frames = m;
            p.lose_frames = n;
            Rig r(p);
            std::vector<std::pair<int, TrackState>> seen;   // (paso, estado) en cada cambio
            int step = 0;
            auto run = [&](int count, const Opt& o)
            {
                for (int i = 0; i < count; ++i)
                {
                    ++step;
                    r.go(o);
                    if (r.last.transition) seen.emplace_back(step, r.last.state);
                }
            };
            run(m + 2, Opt{});          // Searching → Tracking en el M-ésimo
            run(n + 3, none());         // Tracking → Lost en el N-ésimo fallo
            run(m + 3, Opt{});          // Lost → Tracking en el M-ésimo
            CHECK(seen.size() == 3);
            CHECK(seen[0].first == m && seen[0].second == T);
            CHECK(seen[1].first == (m + 2) + n && seen[1].second == L);
            CHECK(seen[2].first == (m + 2) + (n + 3) + m && seen[2].second == T);
        }
    }
    // Pérdida y recuperación a través de Unstable: S estables con detección.
    for (const int s : {1, 2, 3, 6})
    {
        Params p = test_params();
        p.settle_frames = s;
        Rig r(p);
        r.go_n(3);
        r.go(blurred());
        CHECK(r.last.state == U);
        for (int i = 1; i <= s; ++i)
        {
            r.go();
            CHECK(r.last.state == (i < s ? U : T));
        }
    }
}

/// Test 5: tras unstable_timeout_frames, Lost con UnstableTimeout; el Held se conserva y nunca se ofrece como actual.
void test_unstable_timeout()
{
    Rig r = make(T);
    r.go(blurred());
    CHECK(r.last.state == U && r.last.counters.unstable_elapsed_frames == 0);
    for (int i = 1; i < 12; ++i)
    {
        r.go(blurred());
        CHECK(r.last.state == U && r.last.counters.unstable_elapsed_frames == static_cast<std::uint64_t>(i));
    }
    r.go(blurred());   // el paso 12.º desde la entrada
    CHECK(r.last.state == L && r.last.lost_cause == LostCause::UnstableTimeout);
    CHECK(r.last.transition && r.last.transition->lost_cause == LostCause::UnstableTimeout);
    CHECK(r.last.vector && r.last.vector->freshness == Freshness::Held && r.last.vector->source_frame_index == 1003);

    // Con huecos de índice el reloj avanza por el salto: aquí 12 fotogramas en tres pasos.
    Rig g = make(T);
    g.go(blurred());
    Opt gap = blurred(); gap.skip = 3;
    g.go(gap);
    g.go(gap);
    CHECK(g.last.state == U && g.last.counters.unstable_elapsed_frames == 8);
    g.go(gap);
    CHECK(g.last.state == L && g.last.lost_cause == LostCause::UnstableTimeout);

    // Si el mismo fotograma completa los estables, gana Tracking (SUPUESTO).
    Params p = test_params();
    p.unstable_timeout_frames = 3;
    Rig w(p);
    w.go_n(3);
    w.go(blurred());
    w.go();
    w.go();
    w.go();   // elapsed 3 y estables 3
    CHECK(w.last.state == T);
}

/// Maniobra sin candidata (fila 3b, D18): no es un fallo, así que solo el reloj de inestabilidad puede llevar a Lost.
void test_maneuver_without_candidate()
{
    // Larga: más pasos que N = 4 sin candidata; acaba en Lost por UnstableTimeout y no por TargetNotFound.
    Rig r = make(T);
    r.go(blurred_none());
    CHECK(r.last.state == U && r.last.unstable_causes == kBlur && r.last.counters.unstable_elapsed_frames == 0);
    for (int i = 1; i < 12; ++i)
    {
        r.go(blurred_none());
        CHECK(r.last.state == U && r.last.counters.miss_count == 0 &&
              r.last.counters.unstable_elapsed_frames == static_cast<std::uint64_t>(i));
    }
    r.go(blurred_none());
    CHECK(r.last.state == L && r.last.lost_cause == LostCause::UnstableTimeout);
    CHECK(r.last.transition && r.last.transition->lost_cause == LostCause::UnstableTimeout);
    CHECK(r.last.vector && r.last.vector->freshness == Freshness::Held && r.last.vector->source_frame_index == 1003);

    // Corta: entra, aguanta sin candidata y vuelve a Tracking con S = 3 fotogramas estables.
    Rig s = make(T);
    s.go_n(3, blurred_none());
    CHECK(s.last.state == U && s.last.counters.miss_count == 0);
    s.go_n(2);
    CHECK(s.last.state == U && s.last.counters.stable_count == 2 && s.last.unstable_causes == kSettling);
    s.go();
    CHECK(s.last.state == T && s.last.vector->freshness == Freshness::Fresh && s.last.lost_cause == LostCause::None);
    CHECK(s.last.transition && s.last.transition->from == U && s.last.transition->to == T);

    // Modo haz: la regla también se aplica, y no se declara Lost por no ver el haz. Sin marcas, el haz ausente sigue
    // sin ser fallo que pierda (sin límite de fallos); con marcas, Unstable y de vuelta a Tracking.
    Rig beam(Params::defaults(Mode::Beam), Mode::Beam);
    beam.go_n(3);
    CHECK(beam.last.state == T);
    beam.go(blurred_none());
    CHECK(beam.last.state == U && beam.last.unstable_causes == kBlur && beam.last.counters.miss_count == 0);
    beam.go_n(10, blurred_none());
    CHECK(beam.last.state == U && beam.last.lost_cause == LostCause::None && beam.last.counters.miss_count == 0);
    beam.go_n(3);
    CHECK(beam.last.state == T && beam.last.vector->freshness == Freshness::Fresh);
    beam.go_n(50, none());   // sin marcas: fallos sin límite, sigue en Tracking
    CHECK(beam.last.state == T && beam.last.lost_cause == LostCause::None);
}

/// Test 7: reinicios.
void test_resets()
{
    for (const ResetReason why : {ResetReason::NewSeries, ResetReason::ModeChange, ResetReason::GeometryChange, ResetReason::Operator})
    {
        Rig r = make(L);
        Opt o = none();
        o.reset = why;
        r.go(o);
        CHECK(r.last.state == S && !r.last.vector && r.last.transition && r.last.transition->reset == why);
        // Tras el reinicio no se mezcla con la serie anterior: hay que volver a confirmar.
        r.go_n(2);
        CHECK(r.last.state == S && !r.last.vector);
        r.go();
        CHECK(r.last.state == T && r.last.vector->source_frame_index == r.index);
    }
}

/// Parámetros por modo (§4.5) y parámetros imposibles (se corrigen con aviso, nunca se cierra).
void test_modes_and_params()
{
    const Params st = Params::defaults(Mode::Stars), sa = Params::defaults(Mode::Satellite), be = Params::defaults(Mode::Beam);
    CHECK(st.confirm_frames == 3 && st.lose_frames == 5 && sa.confirm_frames == 5 && sa.lose_frames == 10);
    CHECK(be.confirm_frames == 3 && !be.lose_frames);
    CHECK(st.settle_frames == 3 && st.post_signal_holdoff_frames == 3 && st.unstable_timeout_frames == 40);
    CHECK(st.jump_threshold_arcsec == 5.0 && st.confirm_radius_arcsec == 5.0 && st.max_gap_for_jump == 2);
    CHECK(!st.stale_after_frames && !st.stale_after_s && !st.jump_threshold_px && !st.confirm_radius_px);

    // Modo haz: sin límite de fallos, nunca Lost por no ver el haz (§4.5, §7.5), pero Unstable sigue con su tiempo máximo.
    Rig beam(be, Mode::Beam);
    beam.go_n(3);
    beam.go_n(1000, none());
    CHECK(beam.last.state == T && beam.last.counters.miss_count == 1000);
    Rig beam_u(be, Mode::Beam);
    beam_u.go_n(3);
    beam_u.go_n(45, blurred());
    CHECK(beam_u.last.state == L && beam_u.last.lost_cause == LostCause::UnstableTimeout);

    // confirm_frames = 1: pasa a Tracking con la primera detección.
    Params one = test_params();
    one.confirm_frames = 1;
    Rig r1(one);
    r1.go();
    CHECK(r1.last.state == T && r1.last.vector->freshness == Freshness::Fresh);

    // Parámetros imposibles.
    Params bad;
    bad.confirm_frames = 0;
    bad.settle_frames = -4;
    bad.lose_frames = 0;
    bad.jump_threshold_arcsec = std::nan("");
    bad.confirm_radius_arcsec = -1.0;
    bad.unstable_timeout_frames = 0;
    bad.post_signal_holdoff_frames = -1;
    bad.max_gap_for_jump = -1;
    bad.jump_threshold_px = -3.0;
    Rig b(bad);
    b.go();
    CHECK(b.last.state == T && !b.last.warnings.empty());   // M corregida a 1
    CHECK(b.machine.params().jump_threshold_arcsec == 5.0 && b.machine.params().confirm_radius_arcsec == 5.0);
    CHECK(!b.machine.params().jump_threshold_px);
}

/// Test 9: sesión.
void test_session()
{
    for (const TrackState state : {S, T, U, L})
    {
        Rig r = make(state);
        r.go(read_status(ReadStatus::EndOfSource));
        CHECK(r.last.session == SessionState::Finished && r.last.state == state);
        r.go(read_status(ReadStatus::EndOfSource));   // idempotente
        CHECK(r.last.session == SessionState::Finished && r.last.input == InputStatus::Finished && r.last.state == state);
        r.go(read_status(ReadStatus::Fatal));         // una vez Finished, no pasa a Failed (nada cambia)
        CHECK(r.last.session == SessionState::Finished);
    }
    Rig f;
    f.go(read_status(ReadStatus::Fatal));
    CHECK(f.last.session == SessionState::Failed && f.last.state == S && f.last.input == InputStatus::Failed);
    // Ninguno pasa a Lost: con la fuente terminada tras Tracking se queda en Tracking.
    Rig t = make(T);
    t.go(read_status(ReadStatus::Fatal));
    CHECK(t.last.state == T && t.last.vector->freshness == Freshness::Fresh);
}

/// Test 12: determinismo. La misma secuencia da la misma salida dos veces.
void test_determinism()
{
    auto run = []
    {
        Rig r;
        std::vector<StepResult> out;
        unsigned seed = 12345;
        for (int i = 0; i < 2000; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            Opt o;
            const unsigned k = (seed >> 16) % 10;
            if (k == 0) o = none();
            else if (k == 1) o.blur = true;
            else if (k == 2) o.mount = MountSignalStatus::Active;
            else if (k == 3) o.read = ReadStatus::Corrupt, o.cand = false;
            else if (k == 4) o.x = 100.0 + static_cast<double>((seed >> 8) % 30);
            o.skip = static_cast<int>((seed >> 4) % 3);
            r.go(o);
            out.push_back(r.last);
        }
        return out;
    };
    const auto a = run(), b = run();
    CHECK(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        CHECK(a[i].state == b[i].state && a[i].unstable_causes == b[i].unstable_causes && a[i].lost_cause == b[i].lost_cause);
        CHECK(a[i].counters.confirm_count == b[i].counters.confirm_count && a[i].counters.dropped == b[i].counters.dropped);
        CHECK(a[i].vector.has_value() == b[i].vector.has_value());
        if (a[i].vector) CHECK(a[i].vector->age_frames == b[i].vector->age_frames);
    }
}

/// Test 15: el vector retenido no caduca por defecto (requisito ROA 05/12) y `stale` solo con edad máxima configurada.
void test_held_without_expiry()
{
    Rig r = make(L);
    r.go_n(5000, none());
    CHECK(r.last.state == L && r.last.vector && r.last.vector->freshness == Freshness::Held && !r.last.vector->stale);
    CHECK(r.last.vector->age_frames == 5004 && !r.last.vector->age_s);   // sin hora ni periodo, age_s ausente

    // stale_after_frames (respaldo sin hora).
    Params p = test_params();
    p.stale_after_frames = 10;
    Rig f(p);
    f.go_n(3);
    f.go_n(4, none());   // Lost
    f.go_n(5, none());
    CHECK(f.last.vector->age_frames == 9 && !f.last.vector->stale);
    f.go_n(2, none());
    CHECK(f.last.vector->age_frames == 11 && f.last.vector->stale && f.last.state == L);

    // stale_after_s con hora de la fuente (calidad no Unknown): manda la hora, no el periodo.
    Params q = test_params();
    q.stale_after_s = 1.0;
    q.frame_period_s = 100.0;   // se ignora con hora conocida
    Rig t(q);
    const auto base = std::chrono::system_clock::time_point(std::chrono::seconds(1793215080));
    auto stamp = [&](double s)
    {
        frame_source::FrameTime ft;
        ft.utc = base + std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::duration<double>(s));
        ft.quality = frame_source::TimeQuality::Measured;
        return ft;
    };
    double now = 0.0;
    for (int i = 0; i < 3; ++i) { Opt o; o.time = stamp(now); t.go(o); now += 0.25; }
    CHECK(t.last.state == T);
    for (int i = 0; i < 4; ++i) { Opt o = none(); o.time = stamp(now); t.go(o); now += 0.25; }
    CHECK(t.last.state == L && t.last.vector->age_s && !t.last.vector->stale);   // 1,0 s de edad: no supera el máximo (1,0 s)
    Opt late = none(); late.time = stamp(now + 0.5);
    t.go(late);
    CHECK(t.last.vector->age_s && *t.last.vector->age_s > 1.0 && t.last.vector->stale);

    // Con hora Unknown se deriva age_frames × periodo.
    Params w = test_params();
    w.frame_period_s = 0.25;
    w.stale_after_s = 0.6;
    Rig u(w);
    u.go_n(3);
    u.go_n(2, none());
    CHECK(u.last.vector->age_s && std::fabs(*u.last.vector->age_s - 0.5) < 1e-9 && !u.last.vector->stale);
    u.go(none());
    CHECK(u.last.vector->stale);
}

/// `Unstable` nunca va sin causa: `Settling` cubre también el recuento de `settle_frames` (tras el holdoff y al entrar por
/// una causa de imagen), incluidos los fallos de ese tramo [Decidido, 26/12/2026]. El banco ya comprueba la máscara no
/// vacía en cada paso; aquí se fija además cuál es.
void test_unstable_never_without_cause()
{
    // Entrada por emborronamiento: la entrada lleva Blur; los S fotogramas siguientes (S = 3) llevan Settling.
    Rig b = make(U);
    CHECK(b.last.unstable_causes == kBlur);
    b.go();
    CHECK(b.last.state == U && b.last.unstable_causes == kSettling && b.last.counters.stable_count == 1);
    b.go();
    CHECK(b.last.state == U && b.last.unstable_causes == kSettling && b.last.counters.stable_count == 2);
    b.go();   // el tercero estable devuelve a Tracking
    CHECK(b.last.state == T && b.last.unstable_causes == 0);

    // Un fallo dentro del recuento (sin candidata) tampoco deja la máscara vacía; y una causa de imagen se suma o manda.
    Rig f = make(U);
    f.go();
    f.go(none());
    CHECK(f.last.state == U && f.last.unstable_causes == kSettling && f.last.counters.stable_count == 0 && f.last.counters.miss_count == 1);
    f.go(at_px(120));
    CHECK(f.last.state == U && f.last.unstable_causes == kJump);

    // Tras la señal: holdoff (Settling) y luego el recuento de S (Settling), sin ningún paso vacío (holdoff 2, S 3).
    Rig s = make(T);
    s.go(signal(true));
    CHECK(s.last.state == U && s.last.unstable_causes == kSignal);
    int unstable_steps = 0;
    for (int k = 0; k < 20 && s.last.state == U; ++k)
    {
        s.go();
        if (s.last.state == U) { ++unstable_steps; CHECK(s.last.unstable_causes == kSettling); }
    }
    CHECK(s.last.state == T && unstable_steps == 5);   // desactivación + holdoff 2 + 2 estables; el 3.º estable ya es Tracking
}

/// Caducidad con los dos límites definidos: `stale` si se supera cualquiera de los dos (O) [Decidido, 26/12/2026].
void test_stale_either_limit()
{
    const auto base = std::chrono::system_clock::time_point(std::chrono::seconds(1793215080));
    auto stamp = [&](double s)
    {
        frame_source::FrameTime ft;
        ft.utc = base + std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::duration<double>(s));
        ft.quality = frame_source::TimeQuality::Measured;
        return ft;
    };
    // Dos límites: 10 fotogramas y 1,0 s. `period` es el tiempo entre fotogramas; `lost_steps` los fallos tras Lost.
    auto run = [&](double period, int extra_steps)
    {
        Params p = test_params();
        p.stale_after_frames = 10;
        p.stale_after_s = 1.0;
        Rig r(p);
        double now = 0.0;
        for (int i = 0; i < 3; ++i) { Opt o; o.time = stamp(now); r.go(o); now += period; }
        CHECK(r.last.state == T);
        for (int i = 0; i < 4 + extra_steps; ++i) { Opt o = none(); o.time = stamp(now); r.go(o); now += period; }
        CHECK(r.last.state == L && r.last.vector);
        return *r.last.vector;
    };
    // Ninguno superado: 4 fallos + 2 pasos, 0,1 s por fotograma → 0,6 s y 6 fotogramas.
    auto v = run(0.1, 2);
    CHECK(v.age_frames == 6 && v.age_s && *v.age_s < 1.0 && !v.stale);
    // Solo se supera el de fotogramas (11 fotogramas, 0,011 s): caduca.
    v = run(0.001, 8);
    CHECK(v.age_frames == 12 && v.age_s && *v.age_s < 1.0 && v.stale);
    // Solo se supera el de tiempo (6 fotogramas, 3 s): caduca.
    v = run(0.5, 2);
    CHECK(v.age_frames == 6 && v.age_s && *v.age_s > 1.0 && v.stale);
}

}   // namespace

int main()
{
    test_unstable_never_without_cause();
    test_stale_either_limit();
    test_exact_indices();
    test_unstable_timeout();
    test_maneuver_without_candidate();
    test_resets();
    test_modes_and_params();
    test_session();
    test_determinism();
    test_held_without_expiry();
    std::puts("UT_TrackingScenarios: OK");
    return 0;
}
