#pragma once

// C++ INCLUDES
#include <optional>

// PROJECT INCLUDES
#include "degoras/calibration/bind.hpp"
#include "degoras/calibration/calibration.hpp"
#include "frame_source/frame_source.hpp"

namespace degoras::gui
{

/// Parámetros geométricos estáticos de la sesión necesarios para dibujar el overlay completo
/// (docs/diseno/interfaz_qt.md §5.1). Se calculan desde `libs/calibration` sin duplicar constantes
/// por cámara en la interfaz gráfica.
struct SessionOverlayGeometry
{
    struct FieldStopGeometry
    {
        double x_px = 0.0;
        double y_px = 0.0;
        std::optional<double> radius_px;
    };

    struct CspadGeometry
    {
        double center_x_px = 0.0;
        double center_y_px = 0.0;
        double width_arcsec = 0.0;
        double height_arcsec = 0.0;
        double width_px = 0.0;
        double height_px = 0.0;
    };

    bool valid = false;
    std::optional<double> scale_arcsec_per_px;
    std::optional<double> roll_deg;
    bool mirrored = false;
    std::optional<FieldStopGeometry> field_stop;
    std::optional<CspadGeometry> cspad;
};

/// Calcula `SessionOverlayGeometry` para una serie y opciones de enlace concretas. No lanza.
SessionOverlayGeometry computeSessionOverlayGeometry(
    const calibration::CalibrationSet& calibrationSet,
    const frame_source::SeriesInfo& series,
    const calibration::BindOptions& bindOptions) noexcept;

} // namespace degoras::gui
