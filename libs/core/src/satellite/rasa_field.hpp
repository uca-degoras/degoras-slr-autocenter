/// @file rasa_field.hpp
/// Movimiento del campo de estrellas en la RASA (port de `posiciones_sin_haz`, de `satelite_orientado.py`, y de
/// `desplazamiento_campo`, de `satelite_estatico.py`). Cabecera interna de `core`.

#pragma once

// C++ INCLUDES
#include <optional>     // std::optional
#include <vector>       // std::vector

// OPENCV INCLUDES
#include <opencv2/core.hpp>     // cv::Mat, cv::Point, cv::Point2d

// NAMESPACES
namespace degoras::core::satellite
{

/// Centro de las 120 manchas más grandes del fotograma completo, de mayor a menor, mirando uno de cada dos píxeles. Las
/// coordenadas son enteras porque salen de la caja de la mancha. Se excluyen el cuadrado de semilado `half_side`
/// alrededor de `centre` y todo lo que queda debajo (el objeto y el haz no se mueven y falsearían la votación), y la
/// región del haz.
///
/// `frame` es `CV_16UC1` en la escala de `Frame::image`. Con áreas empatadas va antes la última en orden de lectura; en
/// Python el orden de los empates no está definido.
std::vector<cv::Point> star_positions(const cv::Mat& frame, cv::Point2d centre, double half_side);

/// Cada pareja (estrella de `before`, estrella de `after`) vota un desplazamiento; gana el más repetido. Vacío si no
/// hay tres votos.
std::optional<cv::Point2d> field_shift(const std::vector<cv::Point>& before, const std::vector<cv::Point>& after);

}   // namespace degoras::core::satellite
