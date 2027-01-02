/// @file satellite_detector.cpp
/// Modo satélite: comprueba el fotograma, elige el método por cámara y reinicia la memoria si cambia la serie.

// C++ INCLUDES
#include <cstddef>      // std::size_t
#include <utility>      // std::move

// PROJECT INCLUDES
#include "degoras/core/satellite_detector.hpp"
#include "satellite/mc585.hpp"
#include "satellite/rasa.hpp"

// NAMESPACES
namespace degoras::core
{

struct SatelliteDetector::Impl
{
    explicit Impl(SatelliteConfig config) : rasa(std::move(config.rasa)), mc585(std::move(config.mc585)) {}

    void reset() noexcept
    {
        rasa.reset();
        mc585.reset();
        diagnostics = {};
        width = height = 0;
        series.reset();
    }

    satellite::RasaDetector rasa;
    satellite::Mc585Detector mc585;
    SatelliteDiagnostics diagnostics;
    int width = 0;                              // 0 = aún no se ha visto ningún fotograma
    int height = 0;
    frame_source::PixelFormat format = frame_source::PixelFormat::Mono;
    std::shared_ptr<const frame_source::SeriesInfo> series;     // se guarda para que su dirección no se reutilice
};

SatelliteDetector::SatelliteDetector(SatelliteConfig config) : impl_(std::make_unique<Impl>(std::move(config))) {}

SatelliteDetector::~SatelliteDetector() = default;

DetectionOutcome SatelliteDetector::detect(const frame_source::Frame& frame, const ModeContext&)
{
    Impl& s = *impl_;
    s.diagnostics = {};
    const auto& image = frame.image;
    const bool usable = image.width > 0 && image.height > 0 &&
                        image.px.size() == static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height);
    if (!usable) return {};

    if (s.width != 0 && (image.width != s.width || image.height != s.height || frame.pixel_format != s.format ||
                         frame.series != s.series))
        s.reset();
    s.width = image.width;
    s.height = image.height;
    s.format = frame.pixel_format;
    s.series = frame.series;

    return frame.pixel_format == frame_source::PixelFormat::Mono ? s.rasa.detect(frame, s.diagnostics)
                                                                 : s.mc585.detect(frame, s.diagnostics);
}

void SatelliteDetector::reset() noexcept { impl_->reset(); }

const SatelliteDiagnostics& SatelliteDetector::diagnostics() const noexcept { return impl_->diagnostics; }

}   // namespace degoras::core
