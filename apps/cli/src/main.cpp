/// @file main.cpp
/// degoras-cli: procesa una serie sin GUI y vuelca ejecucion.json, resultados.jsonl y resultados.csv.
/// Códigos de salida: 0 serie procesada (aunque se pierda el blanco), 1 fallo de ejecución, 2 error de uso.

#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <string>

#include "adapters.hpp"
#include "dump.hpp"

namespace fs = std::filesystem;
using namespace degoras;

namespace
{

constexpr const char* kUsage =
    "uso: degoras-cli --input <serie> --camera <id> --mode stars|satellite|beam --output <carpeta> --script <csv>\n"
    "       [--reference <nombre>] [--pace fast|realtime] [--calibration <json>] [--elevation <grados>] [--period-ms <ms>]\n";

struct UtcNow { std::string iso, id; };

UtcNow utc_now()
{
    using namespace std::chrono;
    const auto now = system_clock::now();
    const std::time_t t = system_clock::to_time_t(now);
    const int ms = static_cast<int>(duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000);
    const std::tm tm = *std::gmtime(&t);   // un solo hilo
    char date[32], iso[48], id[48];
    std::strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", &tm);
    std::snprintf(iso, sizeof iso, "%s.%03dZ", date, ms);
    std::strftime(date, sizeof date, "%Y%m%dT%H%M%S", &tm);
    std::snprintf(id, sizeof id, "%s%03dZ", date, ms);
    return {iso, id};
}

int run(int argc, char** argv)
{
    std::map<std::string, std::string> args{{"--input", ""}, {"--camera", ""}, {"--mode", ""}, {"--output", ""},
        {"--reference", ""}, {"--pace", "fast"}, {"--calibration", ""}, {"--elevation", ""}, {"--script", ""}, {"--period-ms", ""}};
    for (int i = 1; i < argc; i += 2)
    {
        const std::string key = argv[i];
        if (key == "--help") { std::cout << kUsage; return 0; }
        if (!args.count(key) || i + 1 >= argc) { std::cerr << "argumento no válido: " << key << '\n' << kUsage; return 2; }
        args[key] = argv[i + 1];
    }

    const std::map<std::string, tracking::Mode> modes{{"stars", tracking::Mode::Stars},
        {"satellite", tracking::Mode::Satellite}, {"beam", tracking::Mode::Beam}};
    const auto pace = args["--pace"];
    if (args["--input"].empty() || args["--camera"].empty() || args["--output"].empty() || args["--script"].empty() || !modes.count(args["--mode"])
        || (pace != "fast" && pace != "realtime"))
    {
        std::cerr << kUsage;
        return 2;
    }

    core::PipelineConfig config;
    config.mode = modes.at(args["--mode"]);
    config.params = tracking::Params::defaults(config.mode);
    config.bind_options.reference = args["--reference"];

    if (const auto& text = args["--elevation"]; !text.empty())
    {
        double deg = 0.0;
        std::size_t used = 0;
        try { deg = std::stod(text, &used); } catch (const std::exception&) { used = 0; }
        if (used != text.size() || !(deg >= 0.0 && deg <= 90.0)) { std::cerr << "--elevation no válida\n"; return 2; }
        config.elevation = calibration::Elevation{deg * 3.14159265358979323846 / 180.0,
                                                  calibration::ElevationSource::Manual};
    }

    if (!args["--calibration"].empty())
    {
        auto loaded = calibration::CalibrationSet::load_file(args["--calibration"]);
        for (const auto& w : loaded.warnings) std::cerr << "aviso: " << w.where << ": " << w.message << '\n';
        for (const auto& e : loaded.errors) std::cerr << "error: " << e.where << ": " << e.message << '\n';
        if (!loaded.set) return 1;
        config.calibration = std::move(*loaded.set);
    }

    std::optional<std::chrono::nanoseconds> period;
    if (const auto& text = args["--period-ms"]; !text.empty())
    {
        double ms = 0.0;
        std::size_t used = 0;
        try { ms = std::stod(text, &used); } catch (const std::exception&) { used = 0; }
        if (used != text.size() || !(ms > 0.0 && ms <= 3600000.0)) { std::cerr << "--period-ms no válido\n"; return 2; }
        period = std::chrono::nanoseconds(static_cast<long long>(ms * 1e6));
    }
    if (pace == "realtime" && !period) { std::cerr << "realtime necesita --period-ms\n"; return 2; }

    std::string error;
    if (!cli::attach_adapters(config, {args["--input"], args["--camera"], pace == "realtime", args["--script"], period}, error))
    {
        std::cerr << error << '\n';
        return 1;
    }

    core::Pipeline pipeline(std::move(config));

    const fs::path dir = args["--output"];
    fs::create_directories(dir);
    std::ofstream jsonl(dir / "resultados.jsonl", std::ios::binary);
    std::ofstream csv(dir / "resultados.csv", std::ios::binary);
    if (!jsonl || !csv) { std::cerr << "no se puede escribir en la carpeta de salida\n"; return 1; }
    csv << cli::csv_header() << '\n';

    const UtcNow start = utc_now();
    std::uint64_t frames = 0;
    double read_sum = 0.0, process_sum = 0.0;
    result::FrameResult last;
    do
    {
        last = pipeline.step();
        // La marca de fin de serie no es un fotograma.
        if (last.input_status == tracking::InputStatus::Finished) break;

        std::string detail;
        if (last.input_status != tracking::InputStatus::Ok || last.session_state == tracking::SessionState::Failed)
            for (const auto& w : last.warnings) detail += (detail.empty() ? "" : "; ") + w;

        const auto timing = pipeline.last_timing();
        jsonl << cli::jsonl_line(last, timing, detail) << '\n';
        csv << cli::csv_line(start.id, last, timing, detail) << '\n';
        ++frames;
        read_sum += timing.read_ms;
        process_sum += timing.process_ms;
    } while (last.session_state == tracking::SessionState::Running && jsonl && csv);

    const bool failed = last.session_state == tracking::SessionState::Failed;
    for (const auto& w : last.warnings) if (failed) std::cerr << w << '\n';

    const auto mean = [frames](double sum) { return frames ? cli::number(sum / static_cast<double>(frames)) : "null"; };
#ifdef __clang__
    const char* toolchain = "clang64";
#else
    const char* toolchain = "ucrt64";
#endif
#ifdef NDEBUG
    const char* build_type = "Release";
#else
    const char* build_type = "Debug";
#endif
    const auto& bound = pipeline.bound();
    std::ofstream meta(dir / "ejecucion.json", std::ios::binary);
    meta << "{\"run_id\":" << cli::quote(start.id)
         << ",\"timestamp_utc\":" << cli::quote(start.iso)
         << ",\"mode\":" << cli::quote(cli::name(pipeline.machine().mode()))
         << ",\"camera_id\":" << cli::quote(args["--camera"])
         << ",\"input\":{\"source\":" << cli::quote(args["--input"]) << ",\"frames\":" << frames
         << ",\"pace\":" << cli::quote(pace) << "}"
         << ",\"calibration\":{\"calibration_state\":" << cli::quote(cli::name(bound.state))
         << ",\"calibration_provisional\":" << (bound.provisional ? "true" : "false")
         << ",\"reference\":" << cli::quote(bound.reference_name) << "}"
         << ",\"detector\":{\"type\":\"scripted\",\"script\":" << cli::quote(args["--script"]) << "}"
         << ",\"build\":{\"toolchain\":" << cli::quote(toolchain) << ",\"type\":" << cli::quote(build_type) << "}"
         << ",\"timing_summary\":{\"read_ms\":" << mean(read_sum) << ",\"process_ms\":" << mean(process_sum) << "}}\n";

    jsonl.flush();
    csv.flush();
    meta.flush();
    if (!jsonl || !csv || !meta) { std::cerr << "error al escribir los resultados\n"; return 1; }
    return failed ? 1 : 0;
}

}   // namespace

int main(int argc, char** argv)
{
    try { return run(argc, argv); }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}