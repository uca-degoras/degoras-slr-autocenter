/// @file rasa_regions.hpp
/// Regiones conexas de una máscara binaria, guardadas por tramos horizontales. Cabecera interna de `core`.
///
/// `image_ops` etiqueta igual sus manchas, pero no expone los tramos. Aquí hacen falta la conectividad 4 del haz y
/// etiquetar el fotograma completo sin una imagen de etiquetas.

#pragma once

// C++ INCLUDES
#include <cstddef>      // std::size_t
#include <vector>       // std::vector

// OPENCV INCLUDES
#include <opencv2/core.hpp>     // cv::Mat

// NAMESPACES
namespace degoras::core::satellite
{

enum class Connectivity { Four, Eight };

/// Tramo [x0, x1) de la fila `y` que pertenece a la región `region`.
struct RegionRun
{
    int y = 0;
    int x0 = 0;
    int x1 = 0;
    std::size_t region = 0;
};

/// Área y caja [x0, x1) × [y0, y1) de una región.
struct Region
{
    int area = 0;
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
};

struct Regions
{
    std::vector<RegionRun> runs;        ///< En orden de lectura.
    std::vector<Region> regions;        ///< En el orden de su primer píxel, como `scipy.ndimage.label`.
};

/// Regiones de los píxeles distintos de cero de `mask` (`CV_8UC1`).
Regions find_regions(const cv::Mat& mask, Connectivity connectivity);

}   // namespace degoras::core::satellite
