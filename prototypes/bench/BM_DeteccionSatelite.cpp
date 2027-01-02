// BM_DeteccionSatelite: pasa una carpeta de PNG por el detector de satélite de core (issue #44) y escribe una línea
// JSON por fotograma. La compara con el prototipo prototypes/python/prototipo_satelite/pruebas/comparar_cpp.py.
//
// Uso: BM_DeteccionSatelite <carpeta> --camara RASA|585MC [opciones]
//
//  - --pipeline: el detector se ejecuta dentro de core::Pipeline con los parámetros del modo satélite (M = 5, N = 10) y
//    cada línea lleva además el estado de la máquina. El detector recibe los mismos fotogramas que sin esta opción.
//  - --calibracion F: JSON de calibraciones (por omisión, config/calibration.json). Solo lo usa --pipeline.
//  - --centro X Y: centro de búsqueda en píxeles (RASA, del sensor; 585MC, del fotograma).
//  - --calientes F: mapa de píxeles calientes de la RASA, [[x, y], ...].
//  - --gate-misses N: fallos tras los que la RASA busca otro objeto (5 en el prototipo).
//  - --sin-maniobra: report_manoeuvre = false.
//  - --max N: como mucho N fotogramas. --salida F: escribe ahí en lugar de en la salida estándar.
//
// `ms` es el tiempo de detect() y `ms_paso`, el del paso del pipeline; ninguno incluye leer ni decodificar el PNG.
// Un resumen sale por la salida de errores. Código de salida: 0 bien, 1 fallo de lectura, 2 argumentos.
//
// C++20 estándar, sin APIs de plataforma.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "degoras/calibration/calibration.hpp"
#include "degoras/core/pipeline.hpp"
#include "degoras/core/satellite_detector.hpp"
#include "frame_source/frame_source.hpp"

namespace
{
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;
namespace core = degoras::core;
namespace fsrc = frame_source;
namespace tracking = degoras::tracking;

struct Options
{
    std::string folder;
    std::string camera;
    std::string calibration = "config/calibration.json";
    std::string output;
    bool pipeline = false;
    std::size_t max_frames = static_cast<std::size_t>(-1);
    core::SatelliteConfig config;
};

/// Detector que pasa la llamada al de satélite y se queda con lo que ha dado y lo que ha tardado. Así las cifras del
/// detector son las mismas con pipeline y sin él.
class Probe final : public core::TargetDetector
{
public:
    explicit Probe(const core::SatelliteConfig& config) : detector_(config) {}

    core::DetectionOutcome detect(const fsrc::Frame& frame, const core::ModeContext& context) override
    {
        last_ = json();
        const auto start = Clock::now();
        const core::DetectionOutcome o = detector_.detect(frame, context);
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        const core::SatelliteDiagnostics& d = detector_.diagnostics();
        last_ = {{"candidata", o.found},        {"x", nullptr},           {"y", nullptr},
                 {"saturado", o.saturated},     {"cambio_global", o.global_change},
                 {"confirmado", d.gate_confirmed}, {"aciertos", d.hits},  {"dudoso", d.doubtful},
                 {"snr", d.snr},                {"en_haz", d.in_beam},    {"maniobra", d.manoeuvre},
                 {"campo", nullptr},            {"color_laser", nullptr}, {"haz", nullptr},
                 {"ms", ms}};
        if (o.found)
        {
            last_["x"] = o.x_px;
            last_["y"] = o.y_px;
        }
        if (d.field_shift)
            last_["campo"] = {d.field_shift->first, d.field_shift->second};
        if (d.laser_colour)
            last_["color_laser"] = {d.laser_colour->first, d.laser_colour->second};
        if (o.beam)
            last_["haz"] = {o.beam->tip_x_px, o.beam->tip_y_px};
        return o;
    }

    void reset() noexcept override { detector_.reset(); }

    /// Lo del último `detect`; nulo si no terminó.
    json take() { return std::exchange(last_, json()); }

private:
    core::SatelliteDetector detector_;
    json last_;
};

const char* state_name(tracking::TrackState s)
{
    switch (s)
    {
        case tracking::TrackState::Searching: return "Searching";
        case tracking::TrackState::Tracking: return "Tracking";
        case tracking::TrackState::Unstable: return "Unstable";
        case tracking::TrackState::Lost: return "Lost";
    }
    return "?";
}

std::unique_ptr<fsrc::FrameSource> make_source(const Options& opt)
{
    fsrc::PngSequenceConfig c;
    c.directory = opt.folder;
    c.camera_id = opt.camera == "RASA" ? "ASI2600MM" : "ASI585MC";
    c.frame_period = std::chrono::milliseconds(opt.camera == "RASA" ? 285 : 240);
    return std::make_unique<fsrc::PngSequenceSource>(c);
}

/// Detector solo: lee, detecta y anota. Devuelve false si un fotograma no se puede leer.
bool run_detector(const Options& opt, std::vector<json>& rows)
{
    const std::unique_ptr<fsrc::FrameSource> source = make_source(opt);
    const fsrc::OpenResult opened = source->open();
    if (!opened.ok)
    {
        std::fprintf(stderr, "no se puede abrir la serie: %s\n", opened.message.c_str());
        return false;
    }
    Probe probe(opt.config);
    const core::ModeContext context{tracking::Mode::Satellite};
    while (rows.size() < opt.max_frames)
    {
        const fsrc::ReadResult r = source->read(std::chrono::milliseconds(0));
        if (r.status == fsrc::ReadStatus::EndOfSource)
            break;
        if (r.status != fsrc::ReadStatus::Ok)
        {
            std::fprintf(stderr, "fotograma %zu ilegible: %s\n", rows.size(), r.message.c_str());
            return false;
        }
        (void)probe.detect(*r.frame, context);
        json row = probe.take();
        row["i"] = r.index;
        rows.push_back(std::move(row));
    }
    return true;
}

/// Igual, dentro del pipeline: cada línea añade lo que publica la máquina de estados.
bool run_pipeline(const Options& opt, std::vector<json>& rows)
{
    auto calibration = degoras::calibration::CalibrationSet::load_file(opt.calibration);
    if (!calibration.set)
    {
        std::fprintf(stderr, "no se puede leer la calibración %s\n", opt.calibration.c_str());
        return false;
    }
    auto owned = std::make_unique<Probe>(opt.config);
    Probe& probe = *owned;
    core::PipelineConfig config;
    config.source = make_source(opt);
    config.calibration = std::move(*calibration.set);
    config.detector = std::move(owned);
    config.mode = tracking::Mode::Satellite;
    config.params = tracking::Params::defaults(tracking::Mode::Satellite);
    core::Pipeline pipeline(std::move(config));
    const fsrc::OpenResult opened = pipeline.open();
    if (!opened.ok)
    {
        std::fprintf(stderr, "no se puede abrir la serie: %s\n", opened.message.c_str());
        return false;
    }
    while (rows.size() < opt.max_frames)
    {
        const degoras::result::FrameResult r = pipeline.step();
        if (r.input_status == tracking::InputStatus::Finished)
            break;
        json row = probe.take();
        if (r.input_status != tracking::InputStatus::Ok || row.is_null())
        {
            std::fprintf(stderr, "fotograma %zu sin detección: %s\n", rows.size(),
                         r.warnings.empty() ? "ilegible" : r.warnings.front().c_str());
            return false;
        }
        row["i"] = r.frame_index;
        row["estado"] = state_name(r.track_state);
        row["causas"] = r.unstable_causes;
        row["fallos"] = r.counters.miss_count;
        row["fresco"] = r.vector && r.vector->freshness == tracking::Freshness::Fresh;
        row["vector"] = r.vector ? json{r.vector->centroid_x_px, r.vector->centroid_y_px} : json();
        row["ms_paso"] = pipeline.last_timing().process_ms;
        rows.push_back(std::move(row));
    }
    return true;
}

void print_summary(const std::vector<json>& rows, bool pipeline)
{
    std::size_t found = 0, confirmed = 0, global_change = 0, unstable = 0, lost = 0;
    std::map<std::string, std::size_t> states;
    std::vector<double> ms;
    std::string previous = "Searching";
    for (const json& r : rows)
    {
        const bool candidate = r["candidata"].get<bool>();
        found += candidate;
        confirmed += candidate && r["confirmado"].get<bool>();
        global_change += r["cambio_global"].get<bool>();
        ms.push_back(r["ms"].get<double>());
        if (!pipeline)
            continue;
        const std::string state = r["estado"].get<std::string>();
        ++states[state];
        unstable += state == "Unstable" && previous != state;
        lost += state == "Lost" && previous != state;
        previous = state;
    }
    std::fprintf(stderr, "%zu fotogramas, %zu con candidata, %zu confirmados, %zu con global_change", rows.size(),
                 found, confirmed, global_change);
    if (!ms.empty())
    {
        std::nth_element(ms.begin(), ms.begin() + static_cast<std::ptrdiff_t>(ms.size() / 2), ms.end());
        std::fprintf(stderr, "; detect, mediana %.1f ms", ms[ms.size() / 2]);
    }
    std::fprintf(stderr, "\n");
    if (pipeline)
    {
        for (const auto& [name, count] : states)
            std::fprintf(stderr, "%s %zu  ", name.c_str(), count);
        std::fprintf(stderr, "| entradas en Unstable %zu, en Lost %zu\n", unstable, lost);
    }
}

/// Lanza std::exception si falta un valor o no es un número.
Options parse(const std::vector<std::string>& args)
{
    Options opt;
    std::size_t i = 0;
    const auto next = [&]() -> const std::string& { return args.at(++i); };
    for (; i < args.size(); ++i)
    {
        const std::string& a = args[i];
        if (a == "--camara")
            opt.camera = next();
        else if (a == "--pipeline")
            opt.pipeline = true;
        else if (a == "--calibracion")
            opt.calibration = next();
        else if (a == "--salida")
            opt.output = next();
        else if (a == "--max")
            opt.max_frames = std::stoul(next());
        else if (a == "--gate-misses")
            opt.config.rasa.gate_misses = std::stoi(next());
        else if (a == "--sin-maniobra")
            opt.config.rasa.report_manoeuvre = false;
        else if (a == "--centro")
        {
            const double x = std::stod(next()), y = std::stod(next());
            opt.config.rasa.search_x_px = x;
            opt.config.rasa.search_y_px = y;
            opt.config.mc585.search_px = {x, y};
        }
        else if (a == "--calientes")
        {
            std::ifstream in(next());
            opt.config.rasa.hot_pixels = json::parse(in).get<std::vector<std::pair<int, int>>>();
        }
        else if (a.rfind("--", 0) == 0 || !opt.folder.empty())
            throw std::invalid_argument("argumento desconocido: " + a);
        else
            opt.folder = a;
    }
    if (opt.folder.empty() || (opt.camera != "RASA" && opt.camera != "585MC"))
        throw std::invalid_argument("faltan la carpeta o --camara RASA|585MC");
    return opt;
}

}   // namespace

int main(int argc, char** argv)
{
    Options opt;
    try
    {
        opt = parse(std::vector<std::string>(argv + 1, argv + argc));
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr,
                     "%s\nUso: BM_DeteccionSatelite <carpeta> --camara RASA|585MC [--pipeline] [--calibracion F]\n"
                     "     [--centro X Y] [--calientes F] [--gate-misses N] [--sin-maniobra] [--max N] [--salida F]\n",
                     e.what());
        return 2;
    }

    std::vector<json> rows;
    if (!(opt.pipeline ? run_pipeline(opt, rows) : run_detector(opt, rows)) || rows.empty())
        return 1;

    std::ofstream file;
    if (!opt.output.empty())
        file.open(opt.output);
    std::ostream& out = opt.output.empty() ? std::cout : file;
    for (const json& r : rows)
        out << r.dump() << '\n';
    out.flush();
    if (!out)
    {
        std::fprintf(stderr, "no se puede escribir la salida\n");
        return 1;
    }
    print_summary(rows, opt.pipeline);
    return 0;
}
