// Aviso «lejos del centro» (docs/diseno/contrato_salida.md §3; calibracion.md §8.4). Ninguna función lanza.

// C++ INCLUDES
#include <cmath>    // std::hypot, std::isfinite
#include <cstdio>   // std::snprintf

// PROJECT INCLUDES
#include "degoras/result/far_from_center.hpp"

// NAMESPACES
namespace degoras::result
{

bool far_from_center(const calibration::Deviation& deviation, double threshold_arcsec) noexcept
{
    // Sin sky (calibración retenida o sin escala) no se evalúa: quedaría falso (§3).
    if (!deviation.sky || !deviation.sky->dAzCosEl_arcsec || !deviation.sky->dEl_arcsec)
        return false;
    // SUPUESTO: un umbral que no sea finito y positivo no se puede aplicar; no se marca nada.
    if (!std::isfinite(threshold_arcsec) || threshold_arcsec <= 0.0)
        return false;
    const double a = *deviation.sky->dAzCosEl_arcsec;
    const double e = *deviation.sky->dEl_arcsec;
    if (!std::isfinite(a) || !std::isfinite(e))
        return false;
    return std::hypot(a, e) > threshold_arcsec;
}

bool mark_far_from_center(VectorOutput& vector, std::vector<std::string>& warnings,
                          const calibration::Deviation& deviation, double threshold_arcsec) noexcept
{
    const bool far = far_from_center(deviation, threshold_arcsec);
    vector.far_from_center = far;
    if (far)
    {
        try
        {
            char text[160];
            std::snprintf(text, sizeof text,
                          "desvío lejos del centro (%.1f arcsec > umbral de %.1f arcsec): la aproximación plana pierde "
                          "precisión",
                          std::hypot(*deviation.sky->dAzCosEl_arcsec, *deviation.sky->dEl_arcsec), threshold_arcsec);
            warnings.emplace_back(text);
        }
        catch (...)
        {
            // Sin memoria para el aviso: el indicador ya está marcado, que es lo importante.
        }
    }
    return far;
}

}   // namespace degoras::result
