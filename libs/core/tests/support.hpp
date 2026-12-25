// Utilidades de las pruebas de la sesión: configuraciones con MemoryFrameSource y un detector lento.

#pragma once

// C++ INCLUDES
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>

// PROJECT INCLUDES
#include "pipeline_support.hpp"
#include "degoras/core/result_sink.hpp"
#include "degoras/core/session.hpp"

namespace pt
{

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

inline std::vector<std::shared_ptr<const fs::Frame>> memory_frames(std::uint64_t n, const std::shared_ptr<const fs::SeriesInfo>& s)
{
    std::vector<std::shared_ptr<const fs::Frame>> v;
    v.reserve(static_cast<std::size_t>(n));
    for (std::uint64_t k = 0; k < n; ++k) v.push_back(make_frame(k, s));
    return v;
}

/// Detector que devuelve lo mismo para todos los fotogramas (el objetivo en la referencia + (10, 5)), con un retardo
/// opcional por fotograma para simular un detector real.
class SteadyDetector final : public core::TargetDetector
{
public:
    SteadyDetector(double x, double y, std::chrono::microseconds delay = {}) : x_(x), y_(y), delay_(delay) {}
    core::DetectionOutcome detect(const fs::Frame& frame, const core::ModeContext&) override
    {
        if (delay_.count() > 0) std::this_thread::sleep_for(delay_);
        ++calls;
        // Compuerta: el detector espera en el fotograma `gate_at` hasta que el test la abre (sincronización determinista).
        if (frame.index == gate_at)
            while (!gate_open.load()) std::this_thread::sleep_for(milliseconds(1));
        if (throw_at == frame.index) throw std::runtime_error("detector de prueba: fallo forzado");
        core::DetectionOutcome o;
        o.found = true;
        o.x_px = x_;
        o.y_px = y_;
        return o;
    }
    std::atomic<std::uint64_t> calls{0};
    std::uint64_t throw_at = ~0ULL;
    std::uint64_t gate_at = ~0ULL;
    std::atomic<bool> gate_open{true};

private:
    double x_, y_;
    std::chrono::microseconds delay_;
};

/// Posición de la referencia de la calibración enlazada con la serie (para colocar el objetivo respecto a ella).
inline std::pair<double, double> reference_of(const std::shared_ptr<const fs::SeriesInfo>& series)
{
    const calibration::BoundCalibration b = calibration::bind(load_calibration(), *series, {});
    return {b.ref_x_px, b.ref_y_px};
}

struct MemConfig
{
    core::PipelineConfig config;
    SteadyDetector* detector = nullptr;
};

/// Configuración con `n` fotogramas en memoria y un detector constante (con retardo opcional).
inline MemConfig memory_config(std::uint64_t n, const std::shared_ptr<const fs::SeriesInfo>& series,
                               std::chrono::microseconds delay = {})
{
    MemConfig m;
    const auto ref = reference_of(series);
    auto det = std::make_unique<SteadyDetector>(ref.first + 10.0, ref.second + 5.0, delay);
    m.detector = det.get();
    m.config.source = std::make_unique<fs::MemoryFrameSource>(memory_frames(n, series));
    m.config.detector = std::move(det);
    m.config.calibration = load_calibration();
    m.config.params = test_params();
    return m;
}

/// Espera (con sondeo corto) a que `cond` sea verdadera, hasta `timeout`.
template <typename F>
bool wait_until(F cond, milliseconds timeout)
{
    const auto end = Clock::now() + timeout;
    while (Clock::now() < end)
    {
        if (cond()) return true;
        std::this_thread::sleep_for(milliseconds(1));
    }
    return cond();
}

inline double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

}   // namespace pt
