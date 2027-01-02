/// @file rasa_beam.hpp
/// Tratamiento del haz láser en la RASA (port de `satelite_orientado.py`; los nombres de Python, entre paréntesis).
/// Cabecera interna de `core`. Es un paso del detector de satélite, no el detector de haz: nada de esto se publica.
///
/// Las imágenes son `CV_32FC1` en la escala de 0 a 255 y las coordenadas, relativas a la imagen que se pasa.

#pragma once

// C++ INCLUDES
#include <optional>     // std::optional

// OPENCV INCLUDES
#include <opencv2/core.hpp>     // cv::Mat, cv::Point2d, cv::Rect

// NAMESPACES
namespace degoras::core::satellite
{

/// Zona del haz en una imagen.
struct BeamMask
{
    cv::Mat mask;               ///< `CV_8UC1`, 255 dentro. Vacía si no se ve ninguna región.
    int area = 0;               ///< Píxeles de la zona.
    cv::Rect box;               ///< Caja que la contiene.

    /// Hay haz: la zona llega al área mínima.
    bool present() const noexcept;
    /// Hay haz y el píxel está dentro.
    bool contains(int x, int y) const;
};

/// Uno de cada `step` píxeles por eje (`img[::step, ::step]`).
cv::Mat subsample(const cv::Mat& img, int step);

/// Zona grande y alargada que brilla por encima del cielo, a la resolución de `half`, que es la imagen ya reducida con
/// `subsample(img, 2)`. Vacía si no hay ninguna (`mascara_haz`, antes de ampliar).
///
/// Fallo conocido del prototipo, portado tal cual: sin láser, un resplandor alargado del cielo o de una estrella muy
/// brillante se puede tomar por haz (fotograma 32 de la serie de DENEB).
cv::Mat beam_mask_half(const cv::Mat& half);

/// La misma zona al tamaño de la imagen (`mascara_haz`).
BeamMask beam_mask(const cv::Mat& img);

/// Apertura con segmentos orientados como el haz, calculada solo en `beam.box`, que es su tamaño (`fondo_del_haz`). Lo
/// alargado se queda; un punto desaparece. Exige que haya haz. Fuera de la máscara el valor no se usa.
cv::Mat beam_background(const cv::Mat& img, const BeamMask& beam);

/// Resta el fondo del haz y divide por el ruido esperado (`quitar_haz`). Sin haz devuelve la misma imagen, sin copiar.
cv::Mat remove_beam(const cv::Mat& img, const BeamMask& beam);

/// Extremo estrecho de la parte brillante del haz (`punta_haz`).
std::optional<cv::Point2d> beam_tip(const cv::Mat& img, const BeamMask& beam);

}   // namespace degoras::core::satellite
