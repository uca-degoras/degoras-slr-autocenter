/// @file adapters.hpp
/// Montaje de la fuente de fotogramas y de los detectores.
#pragma once

#include <chrono>
#include <optional>
#include <string>

#include "degoras/core/pipeline.hpp"

namespace degoras::cli
{

struct SourceOptions
{
    std::string input;        // carpeta de PNG o fichero de vídeo
    std::string camera_id;
    bool realtime = false;    // false = Fast (PacedSource)
    std::string script;       // guion del detector: index,x,y[,tip_x,tip_y]
    std::optional<std::chrono::nanoseconds> period;   // obligatorio en Realtime
};

/// Rellena `source`, `detector` y, si toca, `beam_detector`. Devuelve falso y el motivo en `error`.
bool attach_adapters(core::PipelineConfig& config, const SourceOptions& options, std::string& error);

}   // namespace degoras::cli