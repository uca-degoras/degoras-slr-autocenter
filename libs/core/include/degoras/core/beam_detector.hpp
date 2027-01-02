// libs/core/include/degoras/core/beam_detector.hpp
// Cabecera pública del detector del haz. Declara los tipos y funciones que usa el resto del proyecto.
// La implementación está en src/beam_detector.cpp.
#pragma once                                   // evita incluir este archivo dos veces en la misma unidad de compilación
#include <optional>                            // std::optional: representa "sin resultado" sin usar excepciones
#include "degoras/core/detector.hpp"           // DetectionOutcome y BeamDetection (tipos del contrato de core)
#include "frame_source/frame_source.hpp"       // frame_source::Frame: entrada del detector

namespace degoras::core::beam {                // espacio de nombres propio del detector de haz

// Tipo de cámara que determina el algoritmo: RASA (ASI2600MM, cono) o 585MC (ASI585MC, segmento).
enum class CameraKind { Rasa, Mc585 };

// Mismos valores que PARAMETROS_DEFECTO del Python. Los umbrales de intensidad están en escala 0-255.
struct BeamParams {
    double green_ratio_threshold = 0.35;  // umbral_verde: exceso relativo de verde mínimo para contar un píxel (585MC)
    double noise_floor           = 11.5;  // umbral_ruido: se resta al exceso antes de normalizar (585MC)
    double gamma                 = 0.20;  // gamma: exponente del realce no lineal (585MC)
    double min_intensity_mc585   = 60.0;  // minimo_adu: máximo suavizado mínimo para declarar haz (585MC)
    double min_intensity_rasa    = 10.0;  // minimo_adu_rasa: máximo suavizado mínimo para declarar haz (RASA)
    double circle_fraction       = 0.85;  // fraccion_circulo: fracción del lado menor que ocupa el círculo de la lente
    double grouping_sensitivity  = 0.88;  // sensibilidad_agrupacion: 0 = agrupación muy estricta, 1 = muy laxa
};

// Entrada: frame. Salida: CameraKind, o nullopt si series es nulo o la cámara no se reconoce.
// Es noexcept porque solo compara cadenas y no reserva memoria.
std::optional<CameraKind> camera_kind(const frame_source::Frame& frame) noexcept;

class BeamDetector {
public:
    // Guarda los parámetros. Si no se pasan, usa los valores por defecto del experimento.
    explicit BeamDetector(BeamParams params = {});

    // Entrada: fotograma (solo lectura).
    // Salida: nullopt si no hay haz o la cámara/formato no es válido; si hay haz, la punta en píxeles de la imagen original.
    // No es noexcept: puede reservar memoria (std::vector) y la barrera de excepciones está en el pipeline.
    std::optional<BeamDetection> detect(const frame_source::Frame& frame) const;

private:
    BeamParams params_;   // parámetros fijos durante la vida del detector
};

}  // namespace degoras::core::beam