// Carga y validación del escenario JSON y expansión de las incidencias aleatorias (simulador.md §5 y §6).

// C++ INCLUDES
#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>
#include <sstream>

// THIRD PARTY INCLUDES
#include <nlohmann/json.hpp>

// PROJECT INCLUDES
#include "degoras/simulator/scenario.hpp"
#include "degoras/simulator/splitmix64.hpp"

// NAMESPACES
namespace degoras::simulator
{

namespace
{

using json = nlohmann::json;

/// Tope de una parada de la cámara simulada: una hora. Evita esperas absurdas por un error al escribir el fichero.
constexpr std::int64_t kMaxStallMs = 3'600'000;
/// Tope de `frames` y de `at`: algo razonable para un índice de fotograma (evita desbordes al sumar).
constexpr std::uint64_t kMaxFrames = 1'000'000'000ULL;

struct Collector
{
    std::vector<ScenarioIssue>& errors;
    void error(const std::string& where, const std::string& message) { errors.push_back({where, message}); }
};

std::string idx(const std::string& base, std::size_t i) { return base + "[" + std::to_string(i) + "]"; }

/// Lee un entero sin signo (≥ 0) de `j`. false, con el error anotado, si no lo es.
bool read_uint(const json& j, const std::string& where, std::uint64_t max, std::uint64_t& out, Collector& c)
{
    if (j.is_number_unsigned())
    {
        out = j.get<std::uint64_t>();
    }
    else if (j.is_number_integer())
    {
        c.error(where, "no puede ser negativo");
        return false;
    }
    else
    {
        c.error(where, "debe ser un entero");
        return false;
    }
    if (out > max)
    {
        c.error(where, "fuera de rango (máximo " + std::to_string(max) + ")");
        return false;
    }
    return true;
}

bool read_string(const json& j, const std::string& where, std::string& out, Collector& c, bool non_empty = true)
{
    if (!j.is_string())
    {
        c.error(where, "debe ser un texto");
        return false;
    }
    out = j.get<std::string>();
    if (non_empty && out.empty())
    {
        c.error(where, "no puede estar vacío");
        return false;
    }
    return true;
}

/// Anota como error cada clave de `obj` que no esté en `allowed`.
void check_keys(const json& obj, const std::string& where, const std::set<std::string>& allowed, Collector& c)
{
    for (auto it = obj.begin(); it != obj.end(); ++it)
        if (!allowed.count(it.key()))
            c.error(where + "." + it.key(), "campo desconocido");
}

void parse_incident(const json& j, const std::string& where, Scenario& s, Collector& c)
{
    if (!j.is_object())
    {
        c.error(where, "cada incidencia debe ser un objeto");
        return;
    }
    check_keys(j, where, {"at", "kind", "frames", "ms", "segment"}, c);
    Incident inc;
    std::string kind_text;
    bool kind_ok = false;
    if (!j.contains("kind"))
        c.error(where + ".kind", "falta");
    else if (read_string(j["kind"], where + ".kind", kind_text, c))
    {
        const auto kind = incident_kind_from_string(kind_text);
        if (!kind)
            c.error(where + ".kind", "tipo desconocido '" + kind_text + "' (target_lost, black, corrupt, gap, stall)");
        else
        {
            inc.kind = *kind;
            kind_ok = true;
        }
    }
    if (!j.contains("at"))
        c.error(where + ".at", "falta");
    else
        read_uint(j["at"], where + ".at", kMaxFrames, inc.at, c);

    if (j.contains("frames"))
    {
        if (kind_ok && inc.kind == IncidentKind::Stall)
            c.error(where + ".frames", "no vale en una parada (stall)");
        else if (read_uint(j["frames"], where + ".frames", kMaxFrames, inc.frames, c) && inc.frames == 0)
            c.error(where + ".frames", "debe ser al menos 1");
    }
    if (kind_ok && inc.kind == IncidentKind::Stall)
    {
        std::uint64_t ms = 0;
        if (!j.contains("ms"))
            c.error(where + ".ms", "falta (milisegundos de la parada)");
        else if (read_uint(j["ms"], where + ".ms", static_cast<std::uint64_t>(kMaxStallMs), ms, c))
        {
            if (ms == 0)
                c.error(where + ".ms", "debe ser mayor que 0");
            inc.stall = std::chrono::milliseconds(static_cast<std::int64_t>(ms));
        }
    }
    else if (j.contains("ms"))
        c.error(where + ".ms", "solo vale en una parada (stall)");

    if (kind_ok && inc.kind == IncidentKind::TargetLost)
    {
        if (!j.contains("segment"))
            c.error(where + ".segment", "falta (nombre del segmento)");
        else if (read_string(j["segment"], where + ".segment", inc.segment, c))
        {
            const bool known = std::any_of(s.segments.begin(), s.segments.end(),
                                           [&](const ScenarioSegment& g) { return g.name == inc.segment; });
            if (!known)
                c.error(where + ".segment", "segmento desconocido '" + inc.segment + "'");
        }
    }
    else if (j.contains("segment"))
        c.error(where + ".segment", "solo vale en target_lost");
    s.incidents.push_back(std::move(inc));
}

/// Ruta del escenario: las absolutas, tal cual; las relativas, respecto a `base` (si hay).
std::string resolve_path(const std::string& p, const std::filesystem::path& base)
{
    if (base.empty() || p.empty())
        return p;
    const std::filesystem::path path(p);
    return path.is_absolute() ? p : (base / path).generic_string();
}

void parse_root(const json& root, Scenario& s, Collector& c, const std::filesystem::path& base)
{
    if (!root.is_object())
    {
        c.error("$", "el escenario debe ser un objeto JSON");
        return;
    }
    check_keys(root, "$", {"version", "series", "camera_id", "frame_period_ms", "seed", "segments", "incidents", "mount", "random"}, c);

    if (!root.contains("version"))
        c.error("$.version", "falta");
    else if (!root["version"].is_number_integer() || root["version"].get<std::int64_t>() != kScenarioVersion)
        c.error("$.version", "versión no soportada (se espera " + std::to_string(kScenarioVersion) + ")");

    if (!root.contains("series"))
        c.error("$.series", "falta (carpeta de PNG)");
    else
        if (read_string(root["series"], "$.series", s.series, c))
            s.series = resolve_path(s.series, base);

    if (root.contains("camera_id"))
    {
        std::string id;
        if (read_string(root["camera_id"], "$.camera_id", id, c))
            s.camera_id = id;
    }
    if (root.contains("frame_period_ms"))
    {
        std::uint64_t ms = 0;
        if (read_uint(root["frame_period_ms"], "$.frame_period_ms", 60000, ms, c))
        {
            if (ms == 0)
                c.error("$.frame_period_ms", "debe ser mayor que 0");
            else
                s.frame_period = std::chrono::milliseconds(static_cast<std::int64_t>(ms));
        }
    }
    // Sin `frame_period_ms` no es un error: `make_simulator` lo fija con las horas de la serie o con la tabla por cámara.
    if (root.contains("seed"))
        read_uint(root["seed"], "$.seed", UINT64_MAX, s.seed, c);

    if (root.contains("segments"))
    {
        const json& arr = root["segments"];
        if (!arr.is_array())
            c.error("$.segments", "debe ser una lista");
        else
            for (std::size_t i = 0; i < arr.size(); ++i)
            {
                const std::string w = idx("$.segments", i);
                if (!arr[i].is_object())
                {
                    c.error(w, "cada segmento debe ser un objeto");
                    continue;
                }
                check_keys(arr[i], w, {"name", "series"}, c);
                ScenarioSegment g;
                bool ok = true;
                if (!arr[i].contains("name") || !read_string(arr[i]["name"], w + ".name", g.name, c))
                {
                    if (!arr[i].contains("name"))
                        c.error(w + ".name", "falta");
                    ok = false;
                }
                if (!arr[i].contains("series") || !read_string(arr[i]["series"], w + ".series", g.series, c))
                {
                    if (!arr[i].contains("series"))
                        c.error(w + ".series", "falta");
                    ok = false;
                }
                if (ok)
                    g.series = resolve_path(g.series, base);
                if (ok && std::any_of(s.segments.begin(), s.segments.end(),
                                      [&](const ScenarioSegment& o) { return o.name == g.name; }))
                    c.error(w + ".name", "nombre repetido '" + g.name + "'");
                else if (ok)
                    s.segments.push_back(std::move(g));
            }
    }
    if (root.contains("incidents"))
    {
        const json& arr = root["incidents"];
        if (!arr.is_array())
            c.error("$.incidents", "debe ser una lista");
        else
            for (std::size_t i = 0; i < arr.size(); ++i)
                parse_incident(arr[i], idx("$.incidents", i), s, c);
    }
    if (root.contains("mount"))
    {
        const json& arr = root["mount"];
        if (!arr.is_array())
            c.error("$.mount", "debe ser una lista");
        else
            for (std::size_t i = 0; i < arr.size(); ++i)
            {
                const std::string w = idx("$.mount", i);
                if (!arr[i].is_object())
                {
                    c.error(w, "cada evento debe ser un objeto");
                    continue;
                }
                check_keys(arr[i], w, {"at", "value"}, c);
                ScenarioMountEvent e;
                if (!arr[i].contains("at"))
                    c.error(w + ".at", "falta");
                else
                    read_uint(arr[i]["at"], w + ".at", kMaxFrames, e.at, c);
                if (!arr[i].contains("value"))
                    c.error(w + ".value", "falta");
                else if (read_string(arr[i]["value"], w + ".value", e.value, c) && e.value != "active" &&
                         e.value != "inactive" && e.value != "link_down" && e.value != "link_up")
                    c.error(w + ".value", "valor desconocido '" + e.value + "' (active, inactive, link_down, link_up)");
                s.mount.push_back(std::move(e));
            }
    }
    if (root.contains("random"))
    {
        const json& r = root["random"];
        if (!r.is_object())
            c.error("$.random", "debe ser un objeto");
        else
        {
            check_keys(r, "$.random", {"corrupt_prob", "black_prob"}, c);
            ScenarioRandom rnd;
            const std::pair<const char*, double ScenarioRandom::*> fields[] = {
                {"corrupt_prob", &ScenarioRandom::corrupt_prob}, {"black_prob", &ScenarioRandom::black_prob}};
            for (const auto& [key, field] : fields)
            {
                if (!r.contains(key))
                    continue;
                const std::string w = std::string("$.random.") + key;
                if (!r[key].is_number())
                    c.error(w, "debe ser un número");
                else
                {
                    const double p = r[key].get<double>();
                    if (!(p >= 0.0 && p <= 1.0))
                        c.error(w, "debe estar entre 0 y 1");
                    else
                        rnd.*field = p;
                }
            }
            if (rnd.corrupt_prob + rnd.black_prob > 1.0)
                c.error("$.random", "la suma de las probabilidades no puede pasar de 1");
            s.random = rnd;
        }
    }
}

}   // namespace

std::optional<std::chrono::milliseconds> default_frame_period(const std::string& camera_id) noexcept
{
    // SUPUESTO, pendiente de confirmar con el ROA (cifras del plan, issue 23). Única tabla del simulador.
    struct Entry { const char* camera_id; std::chrono::milliseconds period; };
    static constexpr Entry kTable[] = {
        {"ASI585MC", std::chrono::milliseconds(240)},    // SFEL
        {"ASI2600MM", std::chrono::milliseconds(285)}};  // RASA
    for (const Entry& e : kTable)
        if (camera_id == e.camera_id)
            return e.period;
    return std::nullopt;
}

ScenarioLoad parse_scenario(std::string_view json_text, const std::filesystem::path& base_dir) noexcept
{
    ScenarioLoad out;
    try
    {
        Collector c{out.errors};
        // allow_exceptions = false: un JSON ilegible da un valor «discarded», no una excepción.
        const json root = json::parse(json_text.begin(), json_text.end(), nullptr, false);
        if (root.is_discarded())
        {
            c.error("$", "JSON ilegible");
            return out;
        }
        Scenario s;
        parse_root(root, s, c, base_dir);
        if (out.errors.empty())
            out.scenario = std::move(s);
    }
    catch (...)
    {
        out.errors.push_back({"$", "error interno al leer el escenario"});
        out.scenario.reset();
    }
    return out;
}

ScenarioLoad load_scenario(const std::filesystem::path& file) noexcept
{
    try
    {
        std::ifstream in(file, std::ios::binary);
        if (!in)
        {
            ScenarioLoad out;
            out.errors.push_back({"$", "no se puede leer el fichero del escenario: " + file.string()});
            return out;
        }
        std::ostringstream text;
        text << in.rdbuf();
        return parse_scenario(text.str(), file.parent_path());
    }
    catch (...)
    {
        ScenarioLoad out;
        out.errors.push_back({"$", "error interno al leer el fichero del escenario"});
        return out;
    }
}

std::vector<Incident> expand_incidents(const Scenario& scenario, std::uint64_t frame_count) noexcept
{
    try
    {
        std::vector<Incident> all = scenario.incidents;
        if (scenario.random)
        {
            SplitMix64 rng(scenario.seed);
            const ScenarioRandom& r = *scenario.random;
            for (std::uint64_t i = 0; i < frame_count; ++i)
            {
                const double u = rng.next_unit();   // un solo sorteo por fotograma, aunque las probabilidades sean 0
                Incident inc;
                inc.at = i;
                inc.frames = 1;
                if (u < r.corrupt_prob)
                    inc.kind = IncidentKind::Corrupt;
                else if (u < r.corrupt_prob + r.black_prob)
                    inc.kind = IncidentKind::Black;
                else
                    continue;
                all.push_back(inc);
            }
        }
        std::stable_sort(all.begin(), all.end(), [](const Incident& a, const Incident& b) { return a.at < b.at; });
        return all;
    }
    catch (...)
    {
        return {};
    }
}

std::string mount_events_text(const Scenario& scenario)
{
    std::string text;
    for (const ScenarioMountEvent& e : scenario.mount)
        text += "mount, frame:" + std::to_string(e.at) + ", " + e.value + "\n";
    return text;
}

}   // namespace degoras::simulator
