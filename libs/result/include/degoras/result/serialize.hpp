/// @file serialize.hpp
/// Serialización de `FrameResult` a JSON (docs/diseno/contrato_salida.md §3). La cabecera no expone nlohmann-json: la
/// función devuelve el texto.

#pragma once

// C++ INCLUDES
#include <string>   // std::string

// PROJECT INCLUDES
#include "degoras/result/frame_result.hpp"

// NAMESPACES
namespace degoras::result
{

/// Serializa el resultado de un fotograma a JSON. No lanza.
///
/// Reglas (§3): claves en snake_case (salvo `dAzCosEl_arcsec`, `dEl_arcsec`, `dAz_arcsec`); enumerados como el
/// identificador de C++; `std::optional` vacío como `null` explícito; NaN o infinito como `null` más un aviso añadido
/// a `warnings`. `laser_beam.correction` lleva las claves de desvío de `vector` y no lleva `reference_used`.
///
/// `indent` < 0 da el texto compacto; ≥ 0, con esa sangría. Si algo falla por dentro devuelve
/// `{"error":"serialization_failed"}` (SUPUESTO: el contrato no fija qué sale en ese caso).
std::string to_json(const FrameResult& result, int indent = -1) noexcept;

}   // namespace degoras::result
