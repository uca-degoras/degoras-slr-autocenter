// Escenario JSON: carga válida, errores acumulados sin excepciones, SplitMix64 y expansión reproducible.

// C++ INCLUDES
#include <filesystem>
#include <fstream>

// PROJECT INCLUDES
#include "degoras/simulator/scenario.hpp"
#include "degoras/simulator/splitmix64.hpp"
#include "support.hpp"

using namespace degoras::simulator;

namespace
{

const char* kValid = R"({
  "version": 1,
  "series": "tests/data/sinteticas/585mc_muestra",
  "camera_id": "ASI585MC",
  "seed": 42,
  "segments": [ {"name": "nubes", "series": "tests/data/sinteticas/rasa_muestra"} ],
  "incidents": [
    {"at": 7, "kind": "stall", "ms": 500},
    {"at": 2, "kind": "target_lost", "frames": 2, "segment": "nubes"},
    {"at": 1, "kind": "black"},
    {"at": 3, "kind": "gap", "frames": 4}
  ],
  "mount": [ {"at": 1, "value": "active"}, {"at": 4, "value": "inactive"} ],
  "random": {"corrupt_prob": 0.1, "black_prob": 0.2}
})";

bool has_error(const ScenarioLoad& l, const std::string& where)
{
    for (const auto& e : l.errors)
        if (e.where == where)
            return true;
    return false;
}

void test_valid()
{
    const ScenarioLoad l = parse_scenario(kValid);
    CHECK(l.errors.empty());
    CHECK(l.scenario.has_value());
    const Scenario& s = *l.scenario;
    CHECK(s.series == "tests/data/sinteticas/585mc_muestra");
    CHECK(s.seed == 42);
    CHECK(s.segments.size() == 1 && s.segments[0].name == "nubes");
    CHECK(s.incidents.size() == 4);
    CHECK(s.incidents[0].kind == IncidentKind::Stall && s.incidents[0].stall == std::chrono::milliseconds(500));
    CHECK(s.incidents[1].frames == 2 && s.incidents[1].segment == "nubes");
    CHECK(s.mount.size() == 2);
    CHECK(s.random && s.random->corrupt_prob == 0.1);
    CHECK(default_frame_period("ASI585MC") == std::chrono::milliseconds(240));
    CHECK(default_frame_period("ASI2600MM") == std::chrono::milliseconds(285));
    CHECK(!default_frame_period("otra"));
    CHECK(s.frame_period == std::nullopt);   // sin periodo explícito: manda la tabla de camera_id (se resuelve al componer)
    CHECK(mount_events_text(s) == "mount, frame:1, active\nmount, frame:4, inactive\n");
}

void test_invalid_never_throws_and_lists_all_errors()
{
    // Varios errores a la vez: se devuelven todos.
    const ScenarioLoad l = parse_scenario(R"({
      "version": 2, "series": 5, "extra": 1,
      "incidents": [ {"at": -1, "kind": "black"}, {"at": 1, "kind": "nada"}, {"kind": "stall"},
                     {"at": 2, "kind": "target_lost", "segment": "no_existe"}, {"at": 3, "kind": "black", "ms": 4} ],
      "mount": [ {"at": 1, "value": "raro"} ],
      "random": {"corrupt_prob": 0.8, "black_prob": 0.5}
    })");
    CHECK(!l.scenario);
    CHECK(has_error(l, "$.version"));
    CHECK(has_error(l, "$.series"));
    CHECK(has_error(l, "$.extra"));
    CHECK(!has_error(l, "$.frame_period_ms"));   // sin periodo no es un error al cargar: se fija al componer
    CHECK(has_error(l, "$.incidents[0].at"));
    CHECK(has_error(l, "$.incidents[1].kind"));
    CHECK(has_error(l, "$.incidents[2].at"));
    CHECK(has_error(l, "$.incidents[2].ms"));
    CHECK(has_error(l, "$.incidents[3].segment"));
    CHECK(has_error(l, "$.incidents[4].ms"));
    CHECK(has_error(l, "$.mount[0].value"));
    CHECK(has_error(l, "$.random"));
    CHECK(l.errors.size() >= 11);

    for (const char* bad : {"", "{", "[]", "null", "42", "\"x\"", "{\"version\": 1}", "\xff\xfe\x00 basura",
                            R"({"version":1,"series":"a","frame_period_ms":0})",
                            R"({"version":1,"series":"a","frame_period_ms":240,"incidents":{}})",
                            R"({"version":1,"series":"a","frame_period_ms":240,"incidents":[7]})",
                            R"({"version":1,"series":"a","frame_period_ms":240,"seed":-3})",
                            R"({"version":1,"series":"a","frame_period_ms":240,"incidents":[{"at":99999999999999,"kind":"black"}]})"})
    {
        const ScenarioLoad r = parse_scenario(bad);
        CHECK(!r.scenario && !r.errors.empty());
    }
    const ScenarioLoad missing = load_scenario("tests/data/no_existe/escenario.json");
    CHECK(!missing.scenario && missing.errors.size() == 1);
}

// Valores de referencia de SplitMix64 con la semilla 0 (la definición del algoritmo): iguales en cualquier toolchain.
void test_splitmix64_reference()
{
    SplitMix64 g(0);
    CHECK(g.next() == 0xE220A8397B1DCDAFULL);
    CHECK(g.next() == 0x6E789E6AA1B965F4ULL);
    CHECK(g.next() == 0x06C45D188009454FULL);
    SplitMix64 h(0);
    for (int i = 0; i < 1000; ++i)
    {
        const double u = h.next_unit();
        CHECK(u >= 0.0 && u < 1.0);
    }
}

void test_expansion()
{
    const Scenario s = *parse_scenario(kValid).scenario;
    const std::vector<Incident> a = expand_incidents(s, 200), b = expand_incidents(s, 200);
    CHECK(a.size() == b.size() && a.size() > 4 + 20);
    for (std::size_t i = 0; i < a.size(); ++i)
        CHECK(a[i].at == b[i].at && a[i].kind == b[i].kind);
    // Ordenadas por índice.
    for (std::size_t i = 1; i < a.size(); ++i)
        CHECK(a[i - 1].at <= a[i].at);
    // Otra semilla, otra lista; la misma proporción aproximada (corrupt 0,1 + black 0,2 sobre 2000 fotogramas).
    Scenario t = s;
    t.seed = 43;
    const std::vector<Incident> c = expand_incidents(t, 200);
    bool differs = c.size() != a.size();
    for (std::size_t i = 0; !differs && i < a.size(); ++i)
        differs = a[i].at != c[i].at || a[i].kind != c[i].kind;
    CHECK(differs);
    Scenario big = s;
    big.incidents.clear();
    const auto many = expand_incidents(big, 20000);
    double corrupt = 0, black = 0;
    for (const Incident& i : many) { corrupt += i.kind == IncidentKind::Corrupt; black += i.kind == IncidentKind::Black; }
    CHECK_NEAR(corrupt / 20000, 0.1, 0.01);
    CHECK_NEAR(black / 20000, 0.2, 0.01);
    // Las primeras 200 de la expansión larga coinciden con la corta: un sorteo por fotograma, en orden.
    std::size_t k = 0;
    for (const Incident& i : many)
        if (i.at < 200 && i.kind != IncidentKind::Stall)
            ++k;
    std::size_t k2 = 0;
    for (const Incident& i : a)
        if (i.at < 200 && (i.kind == IncidentKind::Corrupt || i.kind == IncidentKind::Black)) ++k2;
    CHECK(k2 >= k);   // la corta lleva además las explícitas (black en 1)
    // Sin bloque random solo salen las explícitas.
    Scenario none = s;
    none.random.reset();
    CHECK(expand_incidents(none, 200).size() == 4);
}

// Rutas relativas respecto a la carpeta del fichero de escenario (no del directorio de trabajo); las absolutas, tal cual.
void test_paths_relative_to_scenario_file()
{
    namespace sfs = std::filesystem;
    const sfs::path root = sfs::weakly_canonical(sfs::current_path() / "tests" / "data" / "sinteticas");
    const sfs::path dir = sfs::weakly_canonical(sfs::temp_directory_path() / "degoras_sim_scenario_test");
    sfs::create_directories(dir);
    const sfs::path rel = sfs::relative(root / "585mc_muestra", dir);
    if (rel.empty())
    {
        std::printf("UT_SimulatorScenario: sin ruta relativa entre unidades distintas, se omite la prueba de rutas\n");
        return;
    }
    const std::string abs_other = (root / "rasa_muestra").generic_string();
    const std::string text = std::string(R"({"version":1,"camera_id":"ASI585MC","series":")") + rel.generic_string() +
                             R"(","segments":[{"name":"a","series":")" + abs_other + R"("},{"name":"b","series":"sub/b"}]})";
    {
        std::ofstream out(dir / "escenario.json", std::ios::binary);
        out << text;
    }
    const ScenarioLoad l = load_scenario(dir / "escenario.json");
    CHECK(l.errors.empty() && l.scenario);
    // La serie relativa se resuelve contra la carpeta del escenario: existe y es la de las muestras.
    CHECK(sfs::equivalent(sfs::path(l.scenario->series), root / "585mc_muestra"));
    CHECK(l.scenario->segments[0].series == abs_other);                           // absoluta, tal cual
    CHECK(l.scenario->segments[1].series == (dir / "sub" / "b").generic_string());   // relativa, junto al escenario
    // Sin carpeta base (texto en memoria) se dejan como vienen.
    const ScenarioLoad m = parse_scenario(text);
    CHECK(m.scenario && m.scenario->series == rel.generic_string());
    sfs::remove_all(dir);
}

}   // namespace

int main()
{
    test_valid();
    test_invalid_never_throws_and_lists_all_errors();
    test_splitmix64_reference();
    test_expansion();
    test_paths_relative_to_scenario_file();
    std::printf("UT_SimulatorScenario: OK\n");
    return 0;
}
