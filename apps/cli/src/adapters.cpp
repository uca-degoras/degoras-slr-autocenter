#include "adapters.hpp"

#include <filesystem>
#include <fstream>
#include <locale>
#include <sstream>
#include <vector>

#include "degoras/core/scripted_detector.hpp"

namespace degoras::cli
{
namespace
{

bool parse(const std::string& text, double& value)
{
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    return static_cast<bool>(in >> value) && (in >> std::ws).eof();
}

// Detectores guionizados: los reales (issues 19 y 20) aún no existen.
bool load_script(core::PipelineConfig& config, const std::string& path, std::string& error)
{
    std::ifstream file(path);
    if (!file) { error = "no se puede abrir el guion: " + path; return false; }

    auto target = std::make_unique<core::ScriptedDetector>();
    auto beam = std::make_unique<core::ScriptedBeamDetector>();
    const bool beam_mode = config.mode == tracking::Mode::Beam;
    bool any_tip = false;
    std::string line;
    for (int row = 1; std::getline(file, line); ++row)
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.front() == '#') continue;
        std::vector<std::string> f;
        std::istringstream in(line);
        for (std::string part; std::getline(in, part, ',');) f.push_back(part);

        double index = 0.0, x = 0.0, y = 0.0, tx = 0.0, ty = 0.0;
        const bool tip = f.size() == 5;
        const bool found = f.size() >= 3 && !(f[1].empty() && f[2].empty());
        if ((f.size() != 3 && !tip) || !parse(f[0], index) || index < 0
            || (found && (!parse(f[1], x) || !parse(f[2], y))) || (tip && (!parse(f[3], tx) || !parse(f[4], ty))))
        {
            error = "guion, línea " + std::to_string(row) + " no válida";
            return false;
        }

        const auto i = static_cast<std::uint64_t>(index);
        core::DetectionOutcome outcome;
        outcome.found = found;
        outcome.x_px = x;
        outcome.y_px = y;
        if (beam_mode && (tip || found)) outcome.beam = core::BeamDetection{tip ? tx : x, tip ? ty : y};
        target->set(i, std::move(outcome));
        if (tip && !beam_mode) { beam->set_at(i, tx, ty); any_tip = true; }
    }
    config.detector = std::move(target);
    if (any_tip) config.beam_detector = std::move(beam);
    return true;
}

}   // namespace

bool attach_adapters(core::PipelineConfig& config, const SourceOptions& options, std::string& error)
{
    if (!std::filesystem::is_directory(options.input))
    {
        error = "--input debe ser una carpeta de PNG (frame_source todavía no tiene fuente de vídeo)";
        return false;
    }
    if (!load_script(config, options.script, error)) return false;

    frame_source::PngSequenceConfig png;
    png.directory = options.input;
    png.camera_id = options.camera_id;
    png.frame_period = options.period;
    if (options.period) config.params.frame_period_s = std::chrono::duration<double>(*options.period).count();

    config.source = std::make_unique<frame_source::PacedSource>(
        std::make_unique<frame_source::PngSequenceSource>(std::move(png)),
        options.realtime ? frame_source::PaceMode::Realtime : frame_source::PaceMode::Fast);
    return true;
}

}   // namespace degoras::cli