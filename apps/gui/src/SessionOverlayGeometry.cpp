#include "SessionOverlayGeometry.h"

// C++ INCLUDES
#include <cmath>

namespace degoras::gui
{

SessionOverlayGeometry computeSessionOverlayGeometry(
    const calibration::CalibrationSet& calibrationSet,
    const frame_source::SeriesInfo& series,
    const calibration::BindOptions& bindOptions) noexcept
{
    try {
        SessionOverlayGeometry geom;

        const auto* cam = calibrationSet.find(series.camera_id);
        if (!cam) {
            return geom;
        }

        const auto bound = calibration::bind(calibrationSet, series, bindOptions);
        const bool usableModel =
            (bound.state == calibration::CalibrationState::Ready ||
             bound.state == calibration::CalibrationState::MismatchAccepted) &&
            bound.model.has_value();

        if (usableModel) {
            const auto& model = *bound.model;
            if (std::isfinite(model.arcsecPerPixel) && model.arcsecPerPixel > 0.0) {
                geom.scale_arcsec_per_px = model.arcsecPerPixel;
            }
            if (std::isfinite(model.rollDeg)) {
                geom.roll_deg = model.rollDeg;
            }
            geom.mirrored = model.mirrored;
            geom.valid = geom.scale_arcsec_per_px.has_value() && geom.roll_deg.has_value();
        }

        const int k = bound.reduction_k > 0 ? bound.reduction_k : 1;

        // 1. Geometría de field_stop en píxeles del fotograma (independiente de la referencia activa).
        {
            calibration::BindOptions fsOpts = bindOptions;
            fsOpts.reference = "field_stop";
            fsOpts.manual_reference.reset();
            const auto fsBound = calibration::bind(calibrationSet, series, fsOpts);
            if (fsBound.reference_name == "field_stop" &&
                std::isfinite(fsBound.ref_x_px) && std::isfinite(fsBound.ref_y_px)) {
                SessionOverlayGeometry::FieldStopGeometry fs;
                fs.x_px = fsBound.ref_x_px;
                fs.y_px = fsBound.ref_y_px;

                if (bindOptions.session_field_stop.has_value() &&
                    bindOptions.session_field_stop->radius_px.has_value() &&
                    std::isfinite(*bindOptions.session_field_stop->radius_px) &&
                    *bindOptions.session_field_stop->radius_px > 0.0) {
                    fs.radius_px = *bindOptions.session_field_stop->radius_px / static_cast<double>(k);
                } else if (const auto it = cam->reference_points.find("field_stop");
                           it != cam->reference_points.end() &&
                           it->second.radius_px.has_value() &&
                           std::isfinite(*it->second.radius_px) &&
                           *it->second.radius_px > 0.0) {
                    fs.radius_px = *it->second.radius_px / static_cast<double>(k);
                }

                geom.field_stop = fs;
            }
        }

        // 2. Geometría del C-SPAD (recuadro 73" x 73" con offset Az/El aplicado desde calibración).
        if (cam->cspad.has_value() && usableModel && geom.scale_arcsec_per_px.has_value()) {
            const auto& cspad = *cam->cspad;
            const double wArcsec = cspad.field_arcsec[0];
            const double hArcsec = cspad.field_arcsec[1];

            if (std::isfinite(wArcsec) && wArcsec > 0.0 &&
                std::isfinite(hArcsec) && hArcsec > 0.0) {
                calibration::BindOptions rxOpts = bindOptions;
                rxOpts.reference = "receiver_axis";
                rxOpts.manual_reference.reset();
                const auto rxBound = calibration::bind(calibrationSet, series, rxOpts);

                if (rxBound.reference_name == "receiver_axis" &&
                    std::isfinite(rxBound.ref_x_px) && std::isfinite(rxBound.ref_y_px)) {
                    SessionOverlayGeometry::CspadGeometry cg;
                    cg.center_x_px = rxBound.ref_x_px;
                    cg.center_y_px = rxBound.ref_y_px;
                    cg.width_arcsec = wArcsec;
                    cg.height_arcsec = hArcsec;
                    cg.width_px = wArcsec / *geom.scale_arcsec_per_px;
                    cg.height_px = hArcsec / *geom.scale_arcsec_per_px;
                    geom.cspad = cg;
                }
            }
        }

        return geom;
    } catch (...) {
        return {};
    }
}

} // namespace degoras::gui
