// make_simulator con las series sintéticas pequeñas de tests/data: reproducibilidad, errores, precarga, K forzado,
// control en vivo y montura.

// C++ INCLUDES
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>

// PROJECT INCLUDES
#include "degoras/simulator/simulator.hpp"
#include "support.hpp"

using namespace st;
using namespace degoras::simulator;
namespace tr = degoras::tracking;
namespace ms = degoras::mount_signal;

namespace
{

const char* kSeries = "tests/data/sinteticas/585mc_muestra";
const char* kOther = "tests/data/sinteticas/rasa_muestra";

Scenario base()
{
    Scenario s;
    s.series = kSeries;
    s.camera_id = "ASI585MC";
    s.frame_period = milliseconds(240);
    s.seed = 7;
    return s;
}

SimulatorOptions fast()
{
    SimulatorOptions o;
    o.mode = fs::PaceMode::Fast;
    return o;
}

std::vector<fs::ReadResult> run(SimulatorSetup& s)
{
    CHECK(s.source);
    CHECK(s.source->open().ok);
    std::vector<fs::ReadResult> out;
    for (;;)
    {
        fs::ReadResult r = s.source->read(milliseconds(0));
        if (r.status == fs::ReadStatus::EndOfSource) break;
        out.push_back(std::move(r));
        if (out.back().status == fs::ReadStatus::Fatal || out.size() > 1000) break;
    }
    s.source->close();
    return out;
}

bool has_warning(const SimulatorSetup& s, const char* text)
{
    for (const auto& w : s.warnings)
        if (w.find(text) != std::string::npos) return true;
    return false;
}

std::vector<Seen> seen(const std::vector<fs::ReadResult>& v)
{
    std::vector<Seen> out;
    for (const auto& r : v) out.push_back(seen_of(r));
    return out;
}

std::uint64_t checksum(const fs::ReadResult& r)
{
    std::uint64_t h = 1469598103934665603ULL;
    if (r.frame)
        for (auto p : r.frame->image.px) h = (h ^ p) * 1099511628211ULL;
    return h;
}

void test_plain_series()
{
    SimulatorSetup s = make_simulator(base(), fast());
    CHECK(s.source && s.mount && s.control);
    const auto r = run(s);
    CHECK(r.size() == 5);
    for (std::uint64_t i = 0; i < 5; ++i) CHECK(r[i].status == fs::ReadStatus::Ok && r[i].index == i);
}

// Misma semilla → misma secuencia de incidencias y mismos píxeles; otra semilla → otra.
void test_reproducible_with_seed()
{
    Scenario sc = base();
    sc.random = ScenarioRandom{0.3, 0.3};
    sc.seed = 11;
    SimulatorSetup a = make_simulator(sc, fast()), b = make_simulator(sc, fast());
    CHECK(a.resolved.size() == b.resolved.size() && !a.resolved.empty());
    const auto ra = run(a), rb = run(b);
    CHECK(seen(ra) == seen(rb));
    for (std::size_t i = 0; i < ra.size(); ++i) CHECK(checksum(ra[i]) == checksum(rb[i]));
    // Mismas incidencias con K = 1 y K = 3: la lectura anticipada no cambia el resultado.
    SimulatorOptions o3 = fast();
    o3.read_ahead.workers = 3;
    SimulatorSetup c = make_simulator(sc, o3);
    const auto rc = run(c);
    CHECK(seen(rc) == seen(ra));
    for (std::size_t i = 0; i < ra.size(); ++i) CHECK(checksum(rc[i]) == checksum(ra[i]));
    {
        SimulatorSetup e = make_simulator(sc, o3);
        CHECK(e.source->open().ok);
        CHECK(e.control->stats().read_ahead_workers == 3);   // K forzado, visible desde el control mientras está abierta
        e.source->close();
    }
    // La lista resuelta coincide con las estadísticas.
    const IncidentStats st = c.control->stats().incidents;
    CHECK(st.corrupt + st.black == c.resolved.size());
    // Otra semilla.
    bool differs = false;
    for (std::uint64_t seed = 12; seed < 40 && !differs; ++seed)
    {
        sc.seed = seed;
        SimulatorSetup d = make_simulator(sc, fast());
        differs = seen(run(d)) != seen(ra);
    }
    CHECK(differs);
}

void test_scenario_incidents_and_segment()
{
    Scenario sc = base();
    sc.segments = {ScenarioSegment{"otra", kOther}};
    Incident lost;
    lost.kind = IncidentKind::TargetLost;
    lost.at = 1;
    lost.segment = "otra";
    Incident black;
    black.kind = IncidentKind::Black;
    black.at = 3;
    Incident corrupt;
    corrupt.kind = IncidentKind::Corrupt;
    corrupt.at = 4;
    sc.incidents = {lost, black, corrupt};
    SimulatorSetup plain = make_simulator(base(), fast());
    const auto ref = run(plain);
    SimulatorSetup s = make_simulator(sc, fast());
    const auto r = run(s);
    CHECK(r.size() == 5);
    CHECK(checksum(r[0]) == checksum(ref[0]) && checksum(r[2]) == checksum(ref[2]));
    CHECK(r[1].status == fs::ReadStatus::Ok && checksum(r[1]) != checksum(ref[1]));   // píxeles de la otra serie
    CHECK(r[1].frame->time.utc == ref[1].frame->time.utc);                           // con la hora de la principal
    for (auto p : r[3].frame->image.px) CHECK(p == 0);
    CHECK(r[4].status == fs::ReadStatus::Corrupt);
    const IncidentStats st = s.control->stats().incidents;
    CHECK(st.target_lost == 1 && st.black == 1 && st.corrupt == 1);
}

void test_invalid_inputs_do_not_throw()
{
    Scenario nodir = base();
    nodir.series = "tests/data/no_existe";
    SimulatorSetup a = make_simulator(nodir, fast());
    CHECK(!a.source && !a.mount && !a.control && !a.warnings.empty());

    Scenario noperiod = base();
    noperiod.camera_id.reset();
    noperiod.frame_period.reset();
    SimulatorSetup b = make_simulator(noperiod, fast());
    CHECK(!b.source && !b.warnings.empty());

    Scenario noseg = base();
    noseg.segments = {ScenarioSegment{"x", "tests/data/no_existe"}};
    CHECK(!make_simulator(noseg, fast()).source);

    Scenario unknown = base();
    Incident lost;
    lost.kind = IncidentKind::TargetLost;
    lost.segment = "nadie";
    unknown.incidents = {lost};
    SimulatorSetup c = make_simulator(unknown, fast());
    CHECK(!c.source && !c.warnings.empty());
}

// Periodo: 1. frame_period_ms; 2. mediana de las horas de la serie (≥ 3 válidas); 3. tabla por camera_id.
void test_period_sources()
{
    namespace sfs = std::filesystem;
    const auto series_period = [](SimulatorSetup& s) {
        CHECK(s.source && s.source->open().ok);
        const auto info = s.source->series_info();
        CHECK(info && info->frame_period);
        const auto ms = std::chrono::duration_cast<milliseconds>(*info->frame_period);
        s.source->close();
        return ms;
    };
    // Serie con frame_times.csv: copia de 5 PNG de la muestra con una carpeta de sesión que no coincide con su hora.
    const sfs::path root = sfs::weakly_canonical(sfs::temp_directory_path() / "degoras_sim_period_test");
    sfs::remove_all(root);
    const auto make_series = [&](const char* name, const std::vector<int>& at_ms) {
        const sfs::path dir = root / name / "serie";
        sfs::create_directories(dir);
        std::size_t k = 0;
        for (const auto& e : sfs::directory_iterator(kSeries))
            if (e.path().extension() == ".PNG" || e.path().extension() == ".txt")
                sfs::copy_file(e.path(), dir / e.path().filename());
        std::ofstream csv(root / name / "frame_times.csv");
        csv << "path,utc\n";
        std::vector<std::string> names;
        for (const auto& e : sfs::directory_iterator(dir))
            if (e.path().extension() == ".PNG") names.push_back(e.path().filename().string());
        std::sort(names.begin(), names.end());
        for (const std::string& n : names)
        {
            if (k >= at_ms.size()) break;
            char t[64];
            std::snprintf(t, sizeof t, "2026-10-28T19:24:%02d.%03dZ", at_ms[k] / 1000, at_ms[k] % 1000);
            csv << "serie/" << n << ',' << t << '\n';
            ++k;
        }
        return (dir).generic_string();
    };

    // 1. El escenario manda, aunque la serie tenga horas y la cámara tenga tabla.
    Scenario a = base();
    a.series = make_series("a", {0, 310, 620, 930, 1240});
    a.frame_period = milliseconds(333);
    SimulatorSetup sa = make_simulator(a, fast());
    CHECK(series_period(sa) == milliseconds(333));
    CHECK(has_warning(sa, "frame_period_ms del escenario"));

    // 2. Sin periodo en el escenario: la mediana de las diferencias entre horas (un salto raro no la mueve).
    Scenario b = base();
    b.frame_period.reset();
    b.series = make_series("b", {0, 310, 620, 2000, 2310});   // diferencias 310, 310, 1380, 310 → mediana 310
    SimulatorSetup sb = make_simulator(b, fast());
    CHECK(series_period(sb) == milliseconds(310));
    CHECK(has_warning(sb, "mediana de las diferencias entre las horas de 5 fotogramas"));

    // 3. Con menos de 3 fotogramas válidos: la tabla de la cámara, y el aviso lo dice.
    Scenario c = base();
    c.frame_period.reset();
    c.series = make_series("c", {0, 310});
    SimulatorSetup sc2 = make_simulator(c, fast());
    CHECK(series_period(sc2) == milliseconds(240));
    CHECK(has_warning(sc2, "tabla por camera_id ASI585MC"));
    CHECK(has_warning(sc2, "pendiente de confirmar con el ROA"));

    // 4. Sin horas propias (la muestra no trae csv): también la tabla; sin camera_id, no hay periodo y no se compone.
    Scenario d = base();
    d.frame_period.reset();
    SimulatorSetup sd = make_simulator(d, fast());
    CHECK(series_period(sd) == milliseconds(240) && has_warning(sd, "tabla por camera_id"));
    d.camera_id.reset();
    SimulatorSetup se = make_simulator(d, fast());
    CHECK(!se.source && has_warning(se, "no se pudo fijar el periodo"));
    d.camera_id = "ASI2600MM";
    SimulatorSetup sf = make_simulator(d, fast());
    CHECK(series_period(sf) == milliseconds(285));
    sfs::remove_all(root);
}

void test_preload()
{
    Scenario sc = base();
    SimulatorOptions o = fast();
    o.preload_max_mb = 512;
    SimulatorSetup plain = make_simulator(base(), fast());
    const auto ref = run(plain);
    SimulatorSetup s = make_simulator(sc, o);
    CHECK(s.source);
    const auto r = run(s);
    CHECK(r.size() == 5);
    for (std::size_t i = 0; i < r.size(); ++i) CHECK(checksum(r[i]) == checksum(ref[i]) && r[i].index == i);
    // Con la serie precargada no hay réplicas: K = 1, aunque no se fuerce nada...
    CHECK(s.source->open().ok);
    CHECK(s.control->stats().read_ahead_workers == 1);
    for (const auto& w : s.warnings) CHECK(w.find("precarga") == std::string::npos);   // sin K forzado, sin aviso
    s.source->close();
    // ...y si además se fuerza K, se avisa y se ignora.
    SimulatorOptions forced = o;
    forced.read_ahead.workers = 3;
    SimulatorSetup f = make_simulator(sc, forced);
    CHECK(f.source);
    CHECK(has_warning(f, "la precarga no usa lectura anticipada"));
    CHECK(f.source->open().ok && f.control->stats().read_ahead_workers == 1);
    f.source->close();
    // Precarga con bucle: índices crecientes y vueltas contadas por quien entrega.
    SimulatorOptions pl = o;
    pl.loop = true;
    SimulatorSetup g = make_simulator(sc, pl);
    CHECK(g.source && g.source->open().ok);
    for (std::uint64_t n = 0; n < 12; ++n)
    {
        const fs::ReadResult r = g.source->read(milliseconds(0));
        CHECK(r.status == fs::ReadStatus::Ok && r.index == n && checksum(r) == checksum(ref[n % 5]));
    }
    CHECK(g.control->stats().laps == 2);
    g.source->close();
    // Aviso de tiempo: con el umbral por omisión (5 s) una serie de recortes no avisa; con umbral 0, sí, con la cifra.
    for (const auto& w : s.warnings) CHECK(w.find("tardará") == std::string::npos);
    SimulatorOptions slow = o;
    slow.preload_warn_ms = 0;
    SimulatorSetup w = make_simulator(sc, slow);
    CHECK(w.source && has_warning(w, "la precarga tardará"));
    CHECK(has_warning(w, "5 fotogramas") && has_warning(w, "de decodificación medida"));
    // No cabe: se rechaza con el motivo, sin cargar nada a medias.
    SimulatorOptions tiny = fast();
    tiny.preload_max_mb = 1;
    SimulatorSetup t = make_simulator(sc, tiny);
    CHECK(!t.source && !t.warnings.empty());
}

void test_loop_option()
{
    SimulatorOptions o = fast();
    o.loop = true;
    SimulatorSetup s = make_simulator(base(), o);
    CHECK(s.source && s.source->open().ok);
    for (std::uint64_t n = 0; n < 12; ++n)
    {
        const fs::ReadResult r = s.source->read(milliseconds(0));
        CHECK(r.status == fs::ReadStatus::Ok && r.index == n);
    }
    CHECK(s.control->stats().laps == 2);
    s.source->request_stop();
    CHECK(s.source->read(milliseconds(0)).status == fs::ReadStatus::EndOfSource);
}

void test_control_inject_and_mount()
{
    Scenario sc = base();
    sc.mount = {ScenarioMountEvent{1, "active"}, ScenarioMountEvent{3, "inactive"}};
    SimulatorOptions o = fast();
    o.loop = true;
    SimulatorSetup s = make_simulator(sc, o);
    CHECK(s.source && s.mount && s.control);
    CHECK(s.source->open().ok);
    // Montura por índice, también en la segunda vuelta (índice mod 5).
    fs::FrameTime t;
    t.utc = t0();
    t.quality = fs::TimeQuality::Measured;
    s.control->inject(Incident{IncidentKind::Black, 0, 1, {}, {}});
    const fs::ReadResult r0 = s.source->read(milliseconds(0));
    for (auto p : r0.frame->image.px) CHECK(p == 0);
    CHECK(s.control->stats().incidents.black == 1);
    // La longitud de la vuelta se conoce al terminar la primera: se leen 6 fotogramas (el sexto empieza la segunda).
    for (int i = 0; i < 5; ++i) CHECK(s.source->read(milliseconds(0)).status == fs::ReadStatus::Ok);
    CHECK(s.control->stats().laps == 1);
    // Se ve la señal por índice en un recorrido paralelo con el guion (sin la cadena de imágenes).
    std::vector<tr::MountSignalStatus> got;
    for (std::uint64_t n = 0; n < 10; ++n)
    {
        const ms::MountReading m = s.mount->read(t, n);
        got.push_back(m.status);
    }
    const tr::MountSignalStatus A = tr::MountSignalStatus::Active, I = tr::MountSignalStatus::Inactive;
    CHECK(got[1] == A && got[2] == A && got[3] == I && got[4] == I);
    CHECK(got[6] == A && got[7] == A && got[8] == I);   // índice 6 → posición 1
}

void test_manual_mount_overrides()
{
    SimulatorSetup s = make_simulator(base(), fast());   // sin eventos: NotConfigured hasta que se toque
    fs::FrameTime t;
    t.utc = t0();
    CHECK(s.mount->read(t, 0).status == tr::MountSignalStatus::NotConfigured);
    s.control->set_mount_active(true);
    CHECK(s.mount->read(t, 1).status == tr::MountSignalStatus::Active);
    s.control->set_mount_active(false);
    CHECK(s.mount->read(t, 2).status == tr::MountSignalStatus::Inactive);
}

}   // namespace

int main()
{
    test_plain_series();
    test_reproducible_with_seed();
    test_scenario_incidents_and_segment();
    test_invalid_inputs_do_not_throw();
    test_period_sources();
    test_preload();
    test_loop_option();
    test_control_inject_and_mount();
    test_manual_mount_overrides();
    std::printf("UT_MakeSimulator: OK\n");
    return 0;
}
