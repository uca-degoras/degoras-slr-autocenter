/// @file mc585_ops.hpp
/// Etapas del método de la 585MC sobre una imagen (port de `satelite_585.py`): separar el mosaico, descomponer en luz
/// blanca y láser, localizar el haz, estimar su color y medir el centroide. Sin memoria entre fotogramas: esa es de
/// `Mc585Detector`. Los nombres de Python van entre paréntesis. Cabecera interna de `core`.
///
/// Unidades: los valores van en la escala de 0 a 255 del prototipo (`Frame::image` / 257). «Píxel de trabajo» = bloque
/// de 8 × 8 píxeles del fotograma.

#pragma once

// C++ INCLUDES
#include <array>        // std::array
#include <optional>     // std::optional
#include <utility>      // std::pair
#include <vector>       // std::vector

// OPENCV INCLUDES
#include <opencv2/core.hpp>     // cv::Mat, cv::Point2d

// PROJECT INCLUDES
#include "degoras/core/satellite_detector.hpp"

// NAMESPACES
namespace degoras::core::satellite
{

constexpr int kWorkPixel = 8;           ///< Píxeles del fotograma por píxel de trabajo (`ESCALA`).

using Rgb = std::array<cv::Mat, 3>;     ///< R, G y B, `CV_32FC1` del mismo tamaño.
using Colour = std::pair<double, double>;   ///< R/G y B/G.

/// Mapas de la descomposición, en unidades de verde.
struct LightMaps
{
    cv::Mat white;
    cv::Mat laser;
};

/// Píxeles saturados de un fotograma: por fila, tramos [x0, x1).
using SaturatedRuns = std::vector<std::vector<std::pair<int, int>>>;

/// Centroide medido en el fotograma actual.
struct CurrentCentroid
{
    cv::Point2d position;       ///< En píxeles del fotograma.
    double snr = 0.0;           ///< SNR de la cima.
};

/// Separa el mosaico, quita los píxeles calientes sueltos (mediana de 3 × 3 por plano) y agrupa (`separar_bayer`). Vale
/// para las cuatro fases. Las filas y columnas que no completan un bloque se descartan; un fotograma menor de 8 × 8 da
/// planos vacíos.
Rgb bin_bayer(const frame_source::Frame& frame);

/// Diafragma de campo (`mascara_campo`), `CV_8UC1` con 255 dentro.
cv::Mat field_mask(cv::Size size, const Mc585SatelliteConfig& config);

/// Resuelve luz blanca y láser por mínimos cuadrados (`descomponer`).
LightMaps decompose(const Rgb& rgb, const Colour& white, const Colour& laser);

/// Regiones verdes grandes, dilatadas (`buscar_haz`), `CV_8UC1`. Vacía si no se ve el haz.
cv::Mat find_beam(const Rgb& rgb, const cv::Mat& field, const Mc585SatelliteConfig& config);

/// Color del láser a partir del haz y su alrededor (`estimar_color_laser`). Sin valor si sale fuera de lo admisible.
std::optional<Colour> estimate_laser_colour(const Rgb& rgb, const cv::Mat& beam, const cv::Mat& field);

/// Ruido robusto con un mínimo (`ruido`).
double noise_level(const cv::Mat& map, const cv::Mat& mask = cv::Mat());

/// Centroide «ventana» a media resolución alrededor de `seed` (`centroide_actual`). `seed` y `radius`, en píxeles del
/// fotograma.
CurrentCentroid centroid_current(const frame_source::Frame& frame, cv::Point2d seed, int radius, bool in_beam,
                                 const Colour& white, const Colour& laser);

/// Píxeles del fotograma en bruto que llegan al nivel de saturación.
SaturatedRuns find_saturated(const frame_source::Frame& frame);

/// Si hay varios píxeles saturados a `radius` o menos, en cada eje, de `p` (`esta_saturado`, para un fotograma).
bool is_saturated(const SaturatedRuns& runs, cv::Point2d p, int radius);

}   // namespace degoras::core::satellite
