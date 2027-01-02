/// @file dump.hpp
/// Serialización de `FrameResult` según formato_volcado.md (§8.9).
#pragma once

#include <optional>
#include <string>

#include "degoras/core/pipeline.hpp"

namespace degoras::cli
{

/// Cadena JSON entrecomillada y escapada.
std::string quote(const std::string& text);
/// Número con punto decimal, sin depender de la configuración regional; vacío si no es finito.
std::string number(double value);

std::string jsonl_line(const result::FrameResult& r, const core::Pipeline::StepTiming& t, const std::string& error);
std::string csv_header();
std::string csv_line(const std::string& run_id, const result::FrameResult& r, const core::Pipeline::StepTiming& t,
                     const std::string& error);

const char* name(tracking::Mode v);
const char* name(calibration::CalibrationState v);

}   // namespace degoras::cli