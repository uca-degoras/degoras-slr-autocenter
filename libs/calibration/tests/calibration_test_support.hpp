// Utilidades de los tests de la parte C de calibration: carga de config/calibration.json con ediciones y series
// completas de las dos cámaras.

#pragma once

// C++ INCLUDES
#include <fstream>
#include <functional>
#include <iterator>
#include <string>

// THIRD PARTY INCLUDES
#include <nlohmann/json.hpp>

// PROJECT INCLUDES
#include "check.h"
#include "degoras/calibration/bind.hpp"

namespace cal_test
{

using namespace degoras::calibration;
using frame_source::FlipMode;
using frame_source::PixelFormat;
using frame_source::SeriesInfo;
using json = nlohmann::json;

inline SeriesInfo full_series(const std::string& id)
{
    SeriesInfo s;
    s.camera_id = id;
    if (id == "ASI585MC")
    {
        s.width = 3840;
        s.height = 2160;
        s.sensor_pattern = PixelFormat::BayerRGGB;
        s.acquisition_flip = FlipMode::None;
    }
    else
    {
        s.width = 6248;
        s.height = 4176;
        s.sensor_pattern = PixelFormat::Mono;
        s.acquisition_flip = FlipMode::Horizontal;
    }
    return s;
}

/// Carga config/calibration.json (ruta relativa a la raíz del repositorio) aplicando `edit` al JSON antes.
inline CalibrationSet load_config(const std::function<void(json&)>& edit = nullptr)
{
    std::ifstream in(CALIBRATION_JSON_PATH, std::ios::binary);
    CHECK(in.good());
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    json j = json::parse(text, nullptr, false);
    CHECK(!j.is_discarded());
    if (edit)
        edit(j);
    const LoadResult r = CalibrationSet::load_text(j.dump());
    CHECK(r.errors.empty());
    CHECK(r.set.has_value());
    return *r.set;
}

}   // namespace cal_test
