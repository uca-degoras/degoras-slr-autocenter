// Tabla de eventos × estados de estados.md §8 (test 2 de §13): una función por fila, con una comprobación por cada
// celda (Searching, Tracking, Unstable, Lost). Los invariantes I1 a I6 se comprueban en cada paso (Rig).

// C++ INCLUDES
#include <cstdio>

// PROJECT INCLUDES
#include "support.hpp"

using namespace tt;

namespace
{

constexpr auto S = TrackState::Searching;
constexpr auto T = TrackState::Tracking;
constexpr auto U = TrackState::Unstable;
constexpr auto L = TrackState::Lost;
constexpr TrackState kAll[] = {S, T, U, L};

Opt blurred() { Opt o; o.blur = true; return o; }
Opt series_bad() { Opt o; o.series = true; return o; }
/// Fila 3b: Ok sin candidata, con emborronamiento y/o cambio global.
Opt maneuver(bool blur = true, bool glob = false) { Opt o = none(); o.blur = blur; o.glob = glob; return o; }

bool same_vector(const StepResult& a, const StepResult& b)
{
    if (a.vector.has_value() != b.vector.has_value()) return false;
    if (!a.vector) return true;
    return a.vector->freshness == b.vector->freshness && a.vector->age_frames == b.vector->age_frames &&
           a.vector->source_frame_index == b.vector->source_frame_index;
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 1: Ok con candidata, señal inactiva, fotograma estable

void row1()
{
    // Searching: M = 3 coherentes; el tercero ya es Fresh y no hay vector antes.
    Rig s = make(S);
    s.go();
    CHECK(s.last.state == S && s.last.counters.confirm_count == 1 && !s.last.vector && !s.last.transition);
    s.go(at_px(103));   // a 3 px: coherente (≤ 5 ″ = 5 px)
    CHECK(s.last.state == S && s.last.counters.confirm_count == 2 && !s.last.vector);
    s.go(at_px(104));
    CHECK(s.last.state == T && s.last.vector && s.last.vector->freshness == Freshness::Fresh);
    CHECK(s.last.vector->age_frames == 0 && s.last.vector->source_frame_index == s.index);
    CHECK(s.last.transition && s.last.transition->from == S && s.last.transition->to == T);
    CHECK(s.last.counters.confirm_count == 0);

    // Candidata no coherente pero sin salto (radio de confirmación menor que J): reinicia la cuenta con ella como primera.
    Params p = test_params();
    p.confirm_radius_arcsec = 2.0;
    Rig c(p);
    c.go();
    c.go(at_px(101));
    CHECK(c.last.counters.confirm_count == 2);
    c.go(at_px(105));   // a 4 px: sin salto (≤ 5) pero fuera del radio (2)
    CHECK(c.last.state == S && c.last.counters.confirm_count == 1 && (c.last.unstable_causes == 0));

    // Tracking: Fresh con esta medida, edad 0, miss_count = 0.
    Rig t = make(T);
    t.go(none());
    CHECK(t.last.counters.miss_count == 1 && t.last.vector->freshness == Freshness::Held);
    t.go(at_px(102));
    CHECK(t.last.state == T && !t.last.transition && t.last.counters.miss_count == 0);
    CHECK(t.last.vector->freshness == Freshness::Fresh && t.last.vector->age_frames == 0);
    CHECK(t.last.vector->centroid_x_px == 102.0 && t.last.vector->source_frame_index == t.index);

    // Unstable sin holdoff: stable_count + 1, vector Held, el reloj avanza; con S = 3 pasa a Tracking y ya es Fresh.
    Rig u = make(U);
    u.go();
    CHECK(u.last.state == U && u.last.counters.stable_count == 1 && u.last.counters.unstable_elapsed_frames == 1);
    CHECK(u.last.vector->freshness == Freshness::Held && u.last.unstable_causes == kSettling);
    u.go();
    CHECK(u.last.counters.stable_count == 2);
    u.go();
    CHECK(u.last.state == T && u.last.vector->freshness == Freshness::Fresh && u.last.vector->age_frames == 0);
    CHECK(u.last.transition && u.last.transition->from == U && u.last.transition->to == T);
    CHECK(u.last.counters.stable_count == 0 && u.last.counters.unstable_elapsed_frames == 0);

    // Unstable con holdoff pendiente: holdoff − 1 y no cuenta; después, S estables. Tracking en el 5.º fotograma.
    Rig h = make_settling();
    h.go();
    CHECK(h.last.counters.holdoff_remaining == 1 && h.last.counters.stable_count == 0 && h.last.unstable_causes == kSettling);
    h.go();
    CHECK(h.last.counters.holdoff_remaining == 0 && h.last.counters.stable_count == 0 && h.last.unstable_causes == kSettling);
    h.go();
    CHECK(h.last.counters.stable_count == 1 && h.last.unstable_causes == kSettling);
    h.go();
    CHECK(h.last.state == U && h.last.counters.stable_count == 2);
    h.go();
    CHECK(h.last.state == T && h.last.vector->freshness == Freshness::Fresh);

    // Lost: M detecciones coherentes y estables; antes, el vector sigue Held. El tercero ya es Fresh.
    Rig l = make(L);
    l.go();
    CHECK(l.last.state == L && l.last.counters.confirm_count == 1 && l.last.vector->freshness == Freshness::Held);
    l.go();
    CHECK(l.last.state == L && l.last.counters.confirm_count == 2);
    l.go();
    CHECK(l.last.state == T && l.last.lost_cause == LostCause::None && l.last.vector->freshness == Freshness::Fresh);
    CHECK(l.last.transition && l.last.transition->from == L && l.last.transition->to == T);
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 2: Ok con candidata, señal inactiva, fotograma marcado inestable

void row2()
{
    // Searching: salto → cuenta = 1 con esta como primera; emborronamiento o cambio global → 0.
    Rig s = make(S);
    s.go();
    s.go();
    CHECK(s.last.counters.confirm_count == 2);
    s.go(at_px(120));   // salto de 20 px > 5
    CHECK(s.last.state == S && s.last.counters.confirm_count == 1 && !s.last.vector && !s.last.transition);
    s.go(at_px(121));
    CHECK(s.last.counters.confirm_count == 2);
    s.go(blurred());
    CHECK(s.last.state == S && s.last.counters.confirm_count == 0);
    s.go();
    Opt g = at_px(100); g.glob = true;
    s.go(g);
    CHECK(s.last.counters.confirm_count == 0 && s.last.state == S);

    // Tracking: pasa a Unstable con la causa que corresponda; el fotograma no se usa; miss_count = 0; vector Held.
    for (const auto& [opt, cause] : {std::pair{blurred(), kBlur}, std::pair{g, kGlobal}, std::pair{at_px(120), kJump}})
    {
        Rig t = make(T);
        t.go(none());   // miss_count = 1: la entrada en Unstable lo pone a 0
        t.go(opt);
        CHECK(t.last.state == U && t.last.unstable_causes == cause && t.last.counters.miss_count == 0);
        CHECK(t.last.vector->freshness == Freshness::Held && t.last.vector->source_frame_index == 1003);
        CHECK(t.last.transition && t.last.transition->from == T && t.last.transition->to == U);
        CHECK(t.last.transition->unstable_causes == cause);
    }
    Rig tm = make(T);
    Opt both = at_px(120); both.blur = true;
    tm.go(both);
    CHECK(tm.last.unstable_causes == (kBlur | kJump));

    // Unstable: se queda; stable_count = 0; causas actualizadas; el reloj avanza.
    Rig u = make(U);
    u.go();
    u.go();
    CHECK(u.last.counters.stable_count == 2);
    u.go(at_px(120));
    CHECK(u.last.state == U && u.last.counters.stable_count == 0 && u.last.unstable_causes == kJump);
    CHECK(u.last.counters.unstable_elapsed_frames == 3 && u.last.counters.miss_count == 0 && !u.last.transition);
    Opt b = blurred();
    b.x = 120.0;   // en la posición de la candidata anterior: solo emborronamiento, sin salto
    u.go(b);
    CHECK(u.last.unstable_causes == kBlur && u.last.counters.unstable_elapsed_frames == 4);

    // Lost: salto → 1; emborronamiento o cambio global → 0; sin cambio de estado; vector Held.
    Rig l = make(L);
    l.go();
    l.go();
    l.go(at_px(150));
    CHECK(l.last.state == L && l.last.counters.confirm_count == 1 && l.last.vector->freshness == Freshness::Held);
    l.go(blurred());
    CHECK(l.last.state == L && l.last.counters.confirm_count == 0 && l.last.lost_cause == LostCause::TargetNotFound);
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 3a: Ok sin candidata y sin marcas, señal inactiva

void row3()
{
    Rig s = make(S);
    s.go();
    s.go();
    s.go(none());
    CHECK(s.last.state == S && s.last.counters.confirm_count == 0 && !s.last.vector && !s.last.transition);

    // Tracking: miss + 1 con el último vector Held; con N = 4, Lost (TargetNotFound) en el 4.º fallo exacto.
    Rig t = make(T);
    for (int i = 1; i <= 3; ++i)
    {
        t.go(none());
        CHECK(t.last.state == T && t.last.counters.miss_count == i && t.last.vector->freshness == Freshness::Held);
        CHECK(t.last.vector->age_frames == static_cast<std::uint64_t>(i) && !t.last.transition);
    }
    t.go(none());
    CHECK(t.last.state == L && t.last.lost_cause == LostCause::TargetNotFound && t.last.vector->freshness == Freshness::Held);
    CHECK(t.last.transition && t.last.transition->from == T && t.last.transition->to == L);
    CHECK(t.last.transition->lost_cause == LostCause::TargetNotFound && t.last.counters.miss_count == 0);

    // Unstable sin holdoff: miss + 1, stable = 0, reloj avanza; con N, Lost.
    Rig u = make(U);
    u.go();
    u.go(none());
    CHECK(u.last.state == U && u.last.counters.miss_count == 1 && u.last.counters.stable_count == 0);
    CHECK(u.last.counters.unstable_elapsed_frames == 2 && u.last.vector->freshness == Freshness::Held);
    u.go_n(2, none());
    CHECK(u.last.state == U && u.last.counters.miss_count == 3);
    u.go(none());
    CHECK(u.last.state == L && u.last.lost_cause == LostCause::TargetNotFound);
    // Con holdoff pendiente: holdoff − 1, sin fallo.
    Rig h = make_settling();
    h.go(none());
    CHECK(h.last.state == U && h.last.counters.holdoff_remaining == 1 && h.last.counters.miss_count == 0);

    Rig l = make(L);
    l.go();
    l.go();
    l.go(none());
    CHECK(l.last.state == L && l.last.counters.confirm_count == 0 && l.last.vector->freshness == Freshness::Held);
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 3b: Ok sin candidata, con emborronamiento o cambio global, señal inactiva (maniobra, no fallo)

void row3b()
{
    // Searching: confirm_count = 0; sin cambio de estado ni vector.
    for (const Opt& m : {maneuver(true, false), maneuver(false, true), maneuver(true, true)})
    {
        Rig s = make(S);
        s.go();
        s.go();
        CHECK(s.last.counters.confirm_count == 2);
        s.go(m);
        CHECK(s.last.state == S && s.last.counters.confirm_count == 0 && !s.last.vector && !s.last.transition);
        CHECK(s.last.counters.miss_count == 0);
    }

    // Tracking: pasa a Unstable con la causa o causas marcadas; el fotograma no se usa; miss_count = 0; vector Held.
    for (const auto& [opt, cause] : {std::pair{maneuver(true, false), kBlur}, std::pair{maneuver(false, true), kGlobal},
                                     std::pair{maneuver(true, true), static_cast<std::uint8_t>(kBlur | kGlobal)}})
    {
        Rig t = make(T);
        t.go(none());   // miss_count = 1: la entrada en Unstable lo pone a 0
        CHECK(t.last.counters.miss_count == 1);
        t.go(opt);
        CHECK(t.last.state == U && t.last.unstable_causes == cause && t.last.counters.miss_count == 0);
        CHECK(t.last.vector->freshness == Freshness::Held && t.last.vector->source_frame_index == 1003);
        CHECK(t.last.transition && t.last.transition->from == T && t.last.transition->to == U);
        CHECK(t.last.transition->unstable_causes == cause && t.last.transition->lost_cause == LostCause::None);
    }
    // Aunque ya hubiera N − 1 fallos, la maniobra no es el N-ésimo: no pasa a Lost.
    Rig tn = make(T);
    tn.go_n(3, none());
    CHECK(tn.last.state == T && tn.last.counters.miss_count == 3);
    tn.go(maneuver());
    CHECK(tn.last.state == U && tn.last.unstable_causes == kBlur && tn.last.counters.miss_count == 0);

    // Unstable sin holdoff: se queda; stable_count = 0; causas actualizadas; miss_count = 0; el reloj avanza.
    Rig u = make(U);
    u.go();
    u.go();
    CHECK(u.last.counters.stable_count == 2);
    u.go(maneuver(false, true));
    CHECK(u.last.state == U && u.last.counters.stable_count == 0 && u.last.unstable_causes == kGlobal);
    CHECK(u.last.counters.unstable_elapsed_frames == 3 && u.last.counters.miss_count == 0 && !u.last.transition);
    CHECK(u.last.vector->freshness == Freshness::Held);
    u.go(none());   // un fallo de verdad (fila 3a) cuenta...
    CHECK(u.last.counters.miss_count == 1);
    u.go(maneuver());   // ...y la maniobra lo pone a 0 sin contarse como fallo
    CHECK(u.last.state == U && u.last.counters.miss_count == 0 && u.last.unstable_causes == kBlur);
    CHECK(u.last.counters.unstable_elapsed_frames == 5);

    // Unstable con holdoff pendiente: holdoff − 1, como en la fila 2; la causa nunca queda vacía.
    Rig h = make_settling();
    h.go(maneuver());
    CHECK(h.last.state == U && h.last.counters.holdoff_remaining == 1 && h.last.counters.miss_count == 0);
    CHECK(h.last.counters.stable_count == 0 && h.last.unstable_causes == (kSettling | kBlur));

    // Lost: confirm_count = 0; sin cambio de estado; vector Held.
    Rig l = make(L);
    l.go();
    l.go();
    CHECK(l.last.counters.confirm_count == 2);
    l.go(maneuver());
    CHECK(l.last.state == L && l.last.counters.confirm_count == 0 && l.last.vector->freshness == Freshness::Held);
    CHECK(l.last.lost_cause == LostCause::TargetNotFound && !l.last.transition);

    // Con la señal activa manda la fila 4; con aviso de serie, la fila 5 (SUPUESTO).
    Opt sig = maneuver();
    sig.mount = MountSignalStatus::Active;
    Rig ts = make(T);
    ts.go(sig);
    CHECK(ts.last.state == U && ts.last.unstable_causes == kSignal);
    Opt ser = maneuver();
    ser.series = true;
    Rig tr = make(T);
    tr.go(ser);
    CHECK(tr.last.state == T && tr.last.counters.miss_count == 1);
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 4: Ok con señal activa (con o sin candidata)

void row4()
{
    for (bool with_cand : {true, false})
    {
        // Searching: contadores congelados, sin cambio de estado ni vector.
        Rig s = make(S);
        s.go();
        s.go(signal(true, with_cand));
        CHECK(s.last.state == S && s.last.counters.confirm_count == 1 && !s.last.vector && !s.last.transition);
        s.go(signal(true, with_cand));
        CHECK(s.last.counters.confirm_count == 1);

        // Tracking: Unstable con MountSignal en ese fotograma, que no se usa; vector Held; holdoff cargado.
        Rig t = make(T);
        t.go(signal(true, with_cand));
        CHECK(t.last.state == U && t.last.unstable_causes == kSignal && t.last.vector->freshness == Freshness::Held);
        CHECK(t.last.vector->source_frame_index == 1003 && t.last.transition && t.last.transition->unstable_causes == kSignal);
        CHECK(t.last.counters.miss_count == 0 && t.last.counters.holdoff_remaining == 2);

        // Unstable: sin cambio de estado; MountSignal; estables 0; holdoff reiniciado; reloj detenido; sin fallos.
        Rig u = make(U);
        u.go();
        CHECK(u.last.counters.stable_count == 1 && u.last.counters.unstable_elapsed_frames == 1);
        u.go(signal(true, with_cand));
        CHECK(u.last.state == U && u.last.unstable_causes == kSignal && u.last.counters.stable_count == 0);
        CHECK(u.last.counters.holdoff_remaining == 2 && u.last.counters.unstable_elapsed_frames == 1);
        CHECK(u.last.counters.miss_count == 0 && !u.last.transition);
        u.go_n(5, signal(true, with_cand));
        CHECK(u.last.counters.unstable_elapsed_frames == 1 && u.last.counters.miss_count == 0);

        // Lost: contadores congelados, sin transición, vector Held.
        Rig l = make(L);
        l.go();
        l.go();
        l.go(signal(true, with_cand));
        CHECK(l.last.state == L && l.last.counters.confirm_count == 2 && l.last.vector->freshness == Freshness::Held);
        CHECK(!l.last.transition);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 5: Ok con series_inconsistent

void row5()
{
    Rig s = make(S);
    s.go();
    s.go();
    s.go(series_bad());
    CHECK(s.last.state == S && s.last.counters.confirm_count == 0 && !s.last.vector);

    // Tracking: fallo (la candidata no se usa); N fallos todos de serie → Lost(SeriesInconsistent).
    Rig t = make(T);
    t.go(series_bad());
    CHECK(t.last.state == T && t.last.counters.miss_count == 1 && t.last.vector->freshness == Freshness::Held);
    t.go_n(2, series_bad());
    CHECK(t.last.state == T && t.last.counters.miss_count == 3);
    t.go(series_bad());
    CHECK(t.last.state == L && t.last.lost_cause == LostCause::SeriesInconsistent);
    // Mezcla de causas: no todos de serie → TargetNotFound; Corrupt y serie → no todos de falta de imagen.
    Rig m = make(T);
    m.go(series_bad());
    m.go(series_bad());
    m.go(none());
    m.go(none());
    CHECK(m.last.state == L && m.last.lost_cause == LostCause::TargetNotFound);

    // Unstable: fallo (o holdoff − 1 si está pendiente).
    Rig u = make(U);
    u.go(series_bad());
    CHECK(u.last.counters.miss_count == 1 && u.last.counters.stable_count == 0);
    u.go_n(3, series_bad());
    CHECK(u.last.state == L && u.last.lost_cause == LostCause::SeriesInconsistent);
    Rig h = make_settling();
    h.go(series_bad());
    CHECK(h.last.counters.holdoff_remaining == 1 && h.last.counters.miss_count == 0);

    Rig l = make(L);
    l.go();
    l.go(series_bad());
    CHECK(l.last.state == L && l.last.counters.confirm_count == 0);
}

// ---------------------------------------------------------------------------------------------------------------------
// Filas 6 y 7: Corrupt y Timeout, señal inactiva

void rows6_7()
{
    for (const ReadStatus rs : {ReadStatus::Corrupt, ReadStatus::Timeout})
    {
        const Opt o = read_status(rs);
        Rig s = make(S);
        s.go();
        s.go(o);   // neutro
        CHECK(s.last.state == S && s.last.counters.confirm_count == 1 && s.last.input == InputStatus::NoImage && !s.last.vector);

        Rig t = make(T);
        t.go(o);
        CHECK(t.last.counters.miss_count == 1 && t.last.input == InputStatus::NoImage && t.last.vector->freshness == Freshness::Held);
        t.go_n(3, o);
        CHECK(t.last.state == L && t.last.lost_cause == LostCause::NoImage);

        // Unstable: fallo, y el reloj avanza por el salto de índice (Corrupt) o suma 1 (Timeout, SUPUESTO).
        Rig u = make(U);
        Opt gap = o; gap.skip = 2;
        u.go(gap);
        CHECK(u.last.counters.miss_count == 1 && u.last.counters.stable_count == 0 && u.last.input == InputStatus::NoImage);
        CHECK(u.last.counters.unstable_elapsed_frames == (rs == ReadStatus::Corrupt ? 3u : 1u));
        u.go_n(3, o);
        CHECK(u.last.state == L && u.last.lost_cause == LostCause::NoImage);
        // Con holdoff pendiente: neutro (ni holdoff ni fallo).
        Rig h = make_settling();
        h.go(o);
        CHECK(h.last.counters.holdoff_remaining == 2 && h.last.counters.miss_count == 0 && h.last.state == U);

        Rig l = make(L);
        l.go();
        l.go(o);
        CHECK(l.last.state == L && l.last.counters.confirm_count == 1 && l.last.input == InputStatus::NoImage);
        CHECK(l.last.vector->freshness == Freshness::Held);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 8: Corrupt o Timeout con señal activa

void row8()
{
    for (const ReadStatus rs : {ReadStatus::Corrupt, ReadStatus::Timeout})
    {
        Opt o = read_status(rs);
        o.mount = MountSignalStatus::Active;
        Rig s = make(S);
        s.go();
        s.go(o);
        CHECK(s.last.state == S && s.last.counters.confirm_count == 1 && s.last.input == InputStatus::NoImage && !s.last.vector);

        Rig t = make(T);
        t.go(o);
        CHECK(t.last.state == U && t.last.unstable_causes == kSignal && t.last.input == InputStatus::NoImage);
        CHECK(t.last.vector->freshness == Freshness::Held);

        Rig u = make(U);
        u.go();
        Opt gap = o; gap.skip = 3;
        u.go(gap);
        CHECK(u.last.state == U && u.last.unstable_causes == kSignal && u.last.counters.stable_count == 0);
        CHECK(u.last.counters.holdoff_remaining == 2 && u.last.counters.unstable_elapsed_frames == 1);   // reloj detenido
        CHECK(u.last.counters.miss_count == 0 && u.last.input == InputStatus::NoImage);

        Rig l = make(L);
        l.go();
        l.go(o);
        CHECK(l.last.state == L && l.last.counters.confirm_count == 1 && l.last.input == InputStatus::NoImage);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 9: descartados antes de este fotograma (k = 3 > G = 2)

void row9()
{
    Opt gap; gap.skip = 3;
    Rig s = make(S);
    s.go();
    s.go(gap);
    CHECK(s.last.counters.dropped == 3 && s.last.counters.confirm_count == 2 && s.last.state == S);

    // Tracking: no son fallos; age_frames crece con el salto de índice; el hueco > G impide juzgar el salto.
    Rig t = make(T);
    Opt far_gap = at_px(130); far_gap.skip = 3;
    t.go(far_gap);
    CHECK(t.last.state == T && t.last.counters.dropped == 3 && t.last.counters.miss_count == 0);
    CHECK(t.last.vector->freshness == Freshness::Fresh && t.last.counters.dropped == 3);
    Rig t2 = make(T);
    Opt miss_gap = none(); miss_gap.skip = 3;
    t2.go(miss_gap);
    CHECK(t2.last.counters.miss_count == 1 && t2.last.vector->age_frames == 4 && t2.last.counters.dropped == 3);
    // Con un hueco ≤ G (= 2), el mismo salto sí se juzga.
    Rig t3 = make(T);
    Opt near_gap = at_px(130); near_gap.skip = 2;
    t3.go(near_gap);
    CHECK(t3.last.state == U && t3.last.unstable_causes == kJump && t3.last.counters.dropped == 2);

    // Unstable: el reloj avanza por el salto de índice.
    Rig u = make(U);
    u.go(gap);
    CHECK(u.last.counters.unstable_elapsed_frames == 4 && u.last.counters.dropped == 3 && u.last.counters.miss_count == 0);

    Rig l = make(L);
    l.go(gap);
    CHECK(l.last.counters.dropped == 3 && l.last.counters.confirm_count == 1 && l.last.vector->age_frames == 8);
}

// ---------------------------------------------------------------------------------------------------------------------
// Filas 10 y 11: fin de fuente y error fatal

void rows10_11()
{
    for (const ReadStatus rs : {ReadStatus::EndOfSource, ReadStatus::Fatal})
    {
        const bool fatal = rs == ReadStatus::Fatal;
        for (const TrackState st : kAll)
        {
            Rig r = make(st);
            const StepResult before = r.last;
            r.go(read_status(rs));
            CHECK(r.last.session == (fatal ? SessionState::Failed : SessionState::Finished));
            CHECK(r.last.input == (fatal ? InputStatus::Failed : InputStatus::Finished));
            CHECK(r.last.state == st && r.last.lost_cause == before.lost_cause && r.last.unstable_causes == before.unstable_causes);
            CHECK(r.last.vector.has_value() == before.vector.has_value());
            if (before.vector) CHECK(r.last.vector->freshness == before.vector->freshness);
            CHECK(!r.last.transition);
            // Los pasos posteriores no cambian nada, ni con candidata ni con señal.
            for (const Opt& o : {Opt{}, none(), signal(true), blurred()})
            {
                r.go(o);
                CHECK(r.last.state == st && r.last.session == (fatal ? SessionState::Failed : SessionState::Finished));
                CHECK(r.last.counters.confirm_count == before.counters.confirm_count);
                CHECK(r.last.counters.miss_count == before.counters.miss_count);
                CHECK(r.last.vector.has_value() == before.vector.has_value());
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 12: reinicio

void row12()
{
    for (const TrackState st : kAll)
    {
        Rig r = make(st);
        Opt o = none();
        o.reset = ResetReason::Operator;
        r.go(o);
        CHECK(r.last.state == S && !r.last.vector && r.last.session == SessionState::Running);
        const Counters& c = r.last.counters;
        CHECK(c.confirm_count == 0 && c.miss_count == 0 && c.stable_count == 0 && c.holdoff_remaining == 0);
        CHECK(c.unstable_elapsed_frames == 0 && c.resets == 1);
        CHECK(r.last.transition && r.last.transition->from == st && r.last.transition->to == S);
        CHECK(r.last.transition->reset == ResetReason::Operator);
        // Un segundo reinicio suma otra vez.
        r.go(o);
        CHECK(r.last.counters.resets == 2);
    }
    // SUPUESTO: el fotograma del reinicio ya pertenece a la serie nueva y se procesa en Searching.
    Rig r = make(T);
    Opt o; o.reset = ResetReason::NewSeries;
    r.go(o);
    CHECK(r.last.state == S && r.last.counters.confirm_count == 1 && !r.last.vector);
    // SUPUESTO: el reinicio devuelve la sesión a Running (open() nuevo, §3.2).
    Rig f = make(T);
    f.go(read_status(ReadStatus::Fatal));
    CHECK(f.last.session == SessionState::Failed);
    Opt m; m.reset = ResetReason::ModeChange;
    f.go(m);
    CHECK(f.last.session == SessionState::Running && f.last.state == S);
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 13: cambio de referencia o de calibración (rebind, §9.2)

void row13()
{
    cal::Deviation nd = make_deviation(140.0, 90.0);
    nd.reference_used = "aim_point";

    Rig s = make(S);
    s.rebind(nd);
    s.go();
    CHECK(s.last.state == S && !s.last.vector);   // sin Held, rebind no hace nada

    for (const TrackState st : {T, U, L})
    {
        Rig a = make(st), b = make(st);
        a.rebind(nd);
        a.go(none());
        b.go(none());
        CHECK(a.last.state == b.last.state && a.last.counters.miss_count == b.last.counters.miss_count);
        CHECK(a.last.vector && b.last.vector);
        CHECK(a.last.vector->deviation.dx_px == 40.0 && a.last.vector->deviation.reference_used == "aim_point");
        // Frescura, edad e índice de origen no cambian; el centroide sigue siendo el del vector retenido.
        CHECK(a.last.vector->freshness == b.last.vector->freshness && a.last.vector->age_frames == b.last.vector->age_frames);
        CHECK(a.last.vector->source_frame_index == b.last.vector->source_frame_index);
        CHECK(a.last.vector->centroid_x_px == b.last.vector->centroid_x_px);
        CHECK(b.last.vector->deviation.reference_used == "frame_center");
    }
    // Un desvío no finito se ignora.
    Rig n = make(L);
    cal::Deviation bad = nd;
    bad.dx_px = std::nan("");
    n.rebind(bad);
    n.go(none());
    CHECK(n.last.vector->deviation.dx_px == 0.0);
}

// ---------------------------------------------------------------------------------------------------------------------
// Filas 14 a 17: calibración Missing, Mismatch, MismatchAccepted y ReferenceUnusable; fila 20: señal no configurada

void same_run(const Opt& base, const Opt& variant, TrackState st)
{
    Rig a = make(st), b = make(st);
    for (const Opt& step : {Opt{}, none(), Opt{}, blurred(), Opt{}, Opt{}, Opt{}, none()})
    {
        Opt oa = base, ob = variant;
        oa.cand = ob.cand = step.cand;
        oa.blur = ob.blur = step.blur;
        a.go(oa);
        b.go(ob);
        CHECK(a.last.state == b.last.state && a.last.unstable_causes == b.last.unstable_causes);
        CHECK(a.last.counters.confirm_count == b.last.counters.confirm_count);
        CHECK(a.last.counters.miss_count == b.last.counters.miss_count);
        CHECK(a.last.counters.stable_count == b.last.counters.stable_count);
        CHECK(a.last.jump_check == b.last.jump_check && same_vector(a.last, b.last));
        CHECK(a.last.transition.has_value() == b.last.transition.has_value());
    }
}

void rows14_17_20()
{
    for (const TrackState st : kAll)
    {
        for (const auto c : {cal::CalibrationState::Missing, cal::CalibrationState::Mismatch,
                             cal::CalibrationState::MismatchAccepted, cal::CalibrationState::ReferenceUnusable})
        {
            Opt v; v.calibration = c;
            same_run(Opt{}, v, st);
        }
        Opt nc; nc.mount = MountSignalStatus::NotConfigured;   // fila 20
        same_run(Opt{}, nc, st);
    }

    // Fila 17: ReferenceUnusable no impide arrancar; el desvío trae la referencia pedida y el error, y no se cambia.
    TrackingMachine m(Mode::Stars, test_params());
    StepInput in = make_input(Opt{}, 1);
    in.calibration = cal::CalibrationState::ReferenceUnusable;
    in.candidate->deviation.reference_requested = "diaphragm";
    in.candidate->deviation.sky.reset();
    StepResult r;
    for (int i = 0; i < 3; ++i) { in.index = static_cast<std::uint64_t>(1 + i); r = m.step(in); }
    CHECK(r.state == T && r.vector && r.vector->deviation.reference_requested == "diaphragm");
    CHECK(r.vector->deviation.reference_used == "frame_center" && !r.vector->deviation.sky);

    // Sin escala utilizable (§4.5): con umbral en píxeles se usa; sin él, el salto queda desactivado CON aviso.
    Opt nos; nos.scale.reset(); nos.calibration = cal::CalibrationState::Missing;
    Params pp = test_params();
    pp.jump_threshold_px = 5.0;
    Rig px(pp);
    px.go_n(3, nos);
    CHECK(px.last.state == T && px.last.jump_check == JumpCheck::PixelThreshold && px.last.warnings.empty());
    Opt jmp = nos; jmp.x = 108.0;
    px.go(jmp);
    CHECK(px.last.state == U && px.last.unstable_causes == kJump);

    Rig off;
    off.go_n(3, nos);
    CHECK(off.last.state == T && off.last.jump_check == JumpCheck::Disabled && !off.last.warnings.empty());
    off.go(jmp);   // sin criterio de salto: se acepta, pero se avisa en cada resultado
    CHECK(off.last.state == T && off.last.vector->freshness == Freshness::Fresh && !off.last.warnings.empty());
    // La coherencia de la confirmación no se comprueba con el salto desactivado.
    Rig conf;
    for (const double x : {100.0, 400.0, 50.0})
    {
        Opt o = nos; o.x = x;
        conf.go(o);
    }
    CHECK(conf.last.state == T);
    // Con escala utilizable el aviso desaparece.
    Rig sc;
    sc.go();
    CHECK(sc.last.jump_check == JumpCheck::ArcsecScale && sc.last.warnings.empty());
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 18: sin elevación (la candidata llega con SkyOffset sin dAz y con su DazReason)

void row18()
{
    for (const TrackState st : kAll)
    {
        Rig a = make(st), b = make(st);
        Opt nd; nd.no_daz = true;
        for (int i = 0; i < 6; ++i)
        {
            a.go(nd);
            b.go();
            CHECK(a.last.state == b.last.state && a.last.counters.confirm_count == b.last.counters.confirm_count);
        }
        // Al volver a Tracking, el vector trae dAz ausente con su motivo, sin NaN.
        CHECK(a.last.state == T);
        const auto& sky = a.last.vector->deviation.sky;
        CHECK(sky && !sky->dAz_arcsec && sky->daz_reason == cal::DazReason::ElevationUnavailable);
        CHECK(sky->dAzCosEl_arcsec.has_value() && sky->dEl_arcsec.has_value());
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 19: la señal de montura se desactiva

void row19()
{
    for (const TrackState st : {S, L})
    {
        Rig r = make(st);
        r.go();
        r.go();
        r.go(signal(true));
        CHECK(r.last.counters.confirm_count == 2);   // congelado
        r.go(signal(false));
        CHECK(r.last.state == st && r.last.counters.confirm_count == 1);   // reanuda desde 0: este fotograma es el primero
        r.go();
        r.go(signal(true));
        r.go(signal(false, false));
        CHECK(r.last.counters.confirm_count == 0 && r.last.state == st);
        // Las detecciones anteriores a la maniobra no son comparables: una candidata lejana no cuenta como salto.
        r.go(signal(true));
        r.go(at_px(200));
        CHECK(r.last.state == st && r.last.counters.confirm_count == 1);
    }

    // Tracking: con la señal activa no se está en Tracking (no aplica).
    Rig t = make(T);
    t.go(signal(true));
    CHECK(t.last.state == U);

    // Unstable: inicia el holdoff (Settling), el reloj reanuda. Exacto: holdoff 2 + S 3 → Tracking en el 5.º tras la señal.
    Rig u = make(T);
    u.go_n(5, signal(true));
    CHECK(u.last.counters.unstable_elapsed_frames == 0);
    u.go(signal(false));
    CHECK(u.last.state == U && u.last.unstable_causes == kSettling && u.last.counters.unstable_elapsed_frames == 1);
    CHECK(u.last.counters.holdoff_remaining == 2);
    u.go_n(2, Opt{});
    CHECK(u.last.counters.holdoff_remaining == 0 && u.last.counters.stable_count == 0);
    u.go_n(2, Opt{});
    CHECK(u.last.state == U && u.last.counters.stable_count == 2);
    u.go();
    CHECK(u.last.state == T && u.last.vector->freshness == Freshness::Fresh);

    // Si la señal vuelve a activarse durante el holdoff, éste se reinicia entero.
    Rig h = make_settling();
    h.go();
    CHECK(h.last.counters.holdoff_remaining == 1);
    h.go(signal(true));
    CHECK(h.last.counters.holdoff_remaining == 2 && h.last.unstable_causes == kSignal);
    h.go(signal(false));
    CHECK(h.last.counters.holdoff_remaining == 2);

    // Con la señal activa de forma indefinida el reloj no se agota: queda Unstable y el vector Held.
    Rig long_run = make(T);
    long_run.go_n(500, signal(true));
    CHECK(long_run.last.state == U && long_run.last.counters.unstable_elapsed_frames == 0);
    CHECK(long_run.last.vector->freshness == Freshness::Held && !long_run.last.vector->stale);
}

// ---------------------------------------------------------------------------------------------------------------------
// Fila 21: corte del enlace de la señal de montura (§6.2)

void row21()
{
    Opt lk;
    lk.mount = MountSignalStatus::Inactive;
    lk.link_lost = true;

    // Searching y Lost: más allá del plazo, si estaba activa, como la fila 19; el resultado lo marca.
    for (const TrackState st : {S, L})
    {
        Rig r = make(st);
        r.go();
        r.go(signal(true));
        r.go(lk);
        CHECK(r.last.mount_link_lost && r.last.state == st && r.last.counters.confirm_count == 1);
        // Si no estaba activa, el corte no cambia nada salvo la marca.
        Rig q = make(st);
        q.go();
        q.go(lk);
        CHECK(q.last.mount_link_lost && q.last.counters.confirm_count == 2);
        q.go();
        CHECK(!q.last.mount_link_lost);
    }
    // Tracking: sin cambio de estado ni de vector.
    Rig t = make(T);
    t.go(lk);
    CHECK(t.last.state == T && t.last.mount_link_lost && t.last.vector->freshness == Freshness::Fresh && !t.last.transition);
    // Unstable: si el último valor era activo, equivale a su desactivación (holdoff, Settling); si no, sin efecto.
    Rig u = make(T);
    u.go(signal(true));
    u.go(lk);
    CHECK(u.last.state == U && u.last.unstable_causes == kSettling && u.last.counters.holdoff_remaining == 2 && u.last.mount_link_lost);
    Rig v = make(U);
    v.go();
    v.go(lk);
    CHECK(v.last.counters.stable_count == 2 && v.last.unstable_causes == kSettling && v.last.mount_link_lost);
    // Defensa: un `Active` con el corte marcado se trata como inactiva.
    Opt both = lk;
    both.mount = MountSignalStatus::Active;
    Rig w = make(T);
    w.go(both);
    CHECK(w.last.state == T && w.last.mount_link_lost);
}

}   // namespace

int main()
{
    row1();
    row2();
    row3();
    row3b();
    row4();
    row5();
    rows6_7();
    row8();
    row9();
    rows10_11();
    row12();
    row13();
    rows14_17_20();
    row18();
    row19();
    row21();
    std::puts("UT_TrackingTransitions (filas 1 a 21, con 3a y 3b): OK");
    return 0;
}
