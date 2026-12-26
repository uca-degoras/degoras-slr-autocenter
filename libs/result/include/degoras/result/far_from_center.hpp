/// @file far_from_center.hpp
/// Aviso «lejos del centro» de la aproximación plana (docs/diseno/contrato_salida.md §1 punto 4 y §3;
/// calibracion.md §8.4). Son funciones puras del desvío y de un umbral que se les pasa: no necesitan el estado de la
/// máquina de seguimiento ni sus parámetros.

#pragma once

// C++ INCLUDES
#include <string>   // std::string
#include <vector>   // std::vector

// PROJECT INCLUDES
#include "degoras/result/frame_result.hpp"

// NAMESPACES
namespace degoras::result
{

/// Umbral inicial propuesto por el contrato (§3): 120″, 2 arcmin. SUPUESTO: lo decide el ROA (pregunta abierta 3 de
/// contrato_salida.md §5); quien llama pasa el umbral configurado.
inline constexpr double kDefaultFarFromCenterThresholdArcsec = 120.0;

/// ¿Supera el desvío `|d| = hypot(dAzCosEl, dEl)` el umbral? Usa los arcsec que ya trae `deviation.sky`, sin convertir.
/// Falso, sin evaluar, si no hay `sky`, si falta alguna de las dos componentes, si no son finitas o si el umbral no es
/// finito y mayor que 0. La comparación es estricta (`|d| > umbral`). No lanza.
bool far_from_center(const calibration::Deviation& deviation, double threshold_arcsec) noexcept;

/// Evalúa `far_from_center` y lo deja en `vector.far_from_center`. Si es verdadero, añade un aviso a `warnings`
/// (contrato §3). Si es falso, no añade nada. Devuelve el valor asignado. No lanza.
bool mark_far_from_center(VectorOutput& vector, std::vector<std::string>& warnings,
                          const calibration::Deviation& deviation, double threshold_arcsec) noexcept;

}   // namespace degoras::result
