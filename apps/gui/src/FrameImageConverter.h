#pragma once

// QT INCLUDES
#include <QImage>

// PROJECT INCLUDES
#include "frame_source/frame_source.hpp"

namespace degoras::gui
{

/// Convierte un `frame_source::Frame` (16 bits escalados de `dpot::common::Frame`) a `QImage`
/// (`QImage::Format_Grayscale8`) para su pintado en Qt.
///
/// - Seguro ante puntero nulo o imagen vacía: devuelve un `QImage` nulo.
/// - Si `autoStretch == false`: conversión lineal rápida 16 -> 8 bits (`sample >> 8`).
/// - Si `autoStretch == true`: reescala linealmente [min, max] a [0, 255] para facilitar la
///   visualización de imágenes astronómicas oscuras.
/// - Si `maxDisplayWidth > 0` y `frame->image.width > maxDisplayWidth`: submuestrea con paso
///   entero para evitar saturar el hilo de UI con sensores de gran resolución (p. ej. 6248×4176).
/// - Nunca lanza excepciones.
QImage frameToQImage(
    const frame_source::Frame* frame,
    bool autoStretch = false,
    int maxDisplayWidth = 0) noexcept;

} // namespace degoras::gui
