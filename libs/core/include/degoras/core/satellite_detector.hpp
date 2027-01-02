/// @file satellite_detector.hpp
/// Detector del modo satélite (issue #44): una estrategia de `TargetDetector` que elige el método según la cámara.
/// RASA (monocroma): `satelite_orientado.py`. 585MC (mosaico Bayer): `satelite_585.py`, método `colores`. Los dos
/// prototipos están en `prototypes/python/prototipo_satelite` y sus medidas en
/// `docs/experimentos/2026-12-26_deteccion_satelite.md`.
///
/// Da «candidata o ninguna» en píxeles del fotograma. Confirmar y dar por perdido el blanco es de `TrackingMachine`
/// (estados.md §4); aquí solo hay una ventana de fotogramas y una puerta, para elegir siempre el mismo objeto.

#pragma once

// C++ INCLUDES
#include <memory>       // std::unique_ptr
#include <optional>     // std::optional
#include <utility>      // std::pair
#include <vector>       // std::vector

// PROJECT INCLUDES
#include "degoras/core/detector.hpp"

// NAMESPACES
namespace degoras::core
{

/// Parámetros del método de la RASA. Los umbrales van en la escala de 0 a 255 del prototipo; las longitudes, en píxeles
/// del fotograma. SUPUESTO: con binning o `reduction_k` mayores que 1 no se reescalan (no hay series así).
struct RasaSatelliteConfig
{
    /// Centro de la zona de búsqueda, en píxeles del SENSOR completo. Estimación nuestra con las series del 28/10/2026,
    /// sin confirmar por el ROA (docs/preguntas.md, 9). Se traslada con el recorte y el binning de la serie; si cae fuera
    /// de la imagen, se usa el centro de la imagen.
    double search_x_px = 3060.0;
    double search_y_px = 2110.0;
    int roi_half_side = 500;                ///< Semilado del recorte en el que se trabaja.
    double search_radius = 250.0;           ///< Al adquirir, distancia máxima al centro de búsqueda.

    int median_frames = 5;                  ///< Ventana de la mediana temporal.
    int min_frames = 3;                     ///< Fotogramas mínimos para detectar.

    double k = 5.0;                         ///< SNR mínima de una mancha fuera del haz.
    double k_beam = 7.0;                    ///< SNR mínima de una mancha dentro del haz.
    double beam_tip_gate = 15.0;            ///< Al adquirir, preferencia por un objeto a esta distancia de la punta.

    double gate = 8.0;                      ///< Distancia máxima a la posición anterior.
    int gate_hits = 3;                      ///< Aciertos para que la puerta aguante fallos.
    int gate_misses = 5;                    ///< Fallos seguidos tras los que se busca otra vez en toda la zona.

    bool report_manoeuvre = true;           ///< Avisar con `global_change` si el campo de estrellas da un salto.

    /// Píxeles calientes (x, y) del SENSOR completo; se corrigen con la mediana de sus vecinos. Quien construye el
    /// detector los carga: aquí no se leen ficheros.
    std::vector<std::pair<int, int>> hot_pixels;
};

/// Parámetros del método de la 585MC. «Píxel de trabajo» = bloque de 8 × 8 píxeles del fotograma.
struct Mc585SatelliteConfig
{
    /// Centro de búsqueda en píxeles del fotograma. Vacío: el centro del diafragma de campo.
    std::optional<std::pair<double, double>> search_px;
    /// Diafragma de campo, en fracciones del ancho y del alto (el radio, del ancho).
    double field_cx = 0.5125;
    double field_cy = 0.5278;
    double field_radius = 0.33;

    std::pair<double, double> white_colour{1.10, 1.00};     ///< Color de la luz blanca: R/G y B/G.
    std::pair<double, double> laser_colour{0.10, 0.20};     ///< Color del láser si no se puede estimar.
    bool estimate_laser_colour = true;                      ///< Estimarlo en cada fotograma a partir del haz.

    int median_frames = 3;                  ///< Ventana de la mediana temporal.
    double k = 5.0;                         ///< SNR mínima de una mancha.
    double k_beam_region = 6.0;             ///< SNR mínima para considerar haz una región verde.
    double gate = 6.0;                      ///< Distancia máxima a la posición anterior, en píxeles de trabajo.
    int gate_hits = 3;                      ///< Aciertos con los que el prototipo daba por confirmado el objeto.
};

struct SatelliteConfig
{
    RasaSatelliteConfig rasa;
    Mc585SatelliteConfig mc585;
};

/// Datos del último `detect`, para pruebas y registro. No forman parte de la salida del producto.
struct SatelliteDiagnostics
{
    double snr = 0.0;                       ///< SNR de la mancha elegida; 0 si no hay.
    int hits = 0;                           ///< Aciertos seguidos de la puerta.
    bool gate_confirmed = false;            ///< El prototipo estaría en «siguiendo».
    bool doubtful = false;                  ///< Mancha elegida, pero centroide dudoso: no se da candidata.
    bool in_beam = false;                   ///< La mancha elegida está dentro del haz.
    bool manoeuvre = false;                 ///< Salto del campo de estrellas en este fotograma (RASA).
    std::optional<std::pair<double, double>> field_shift;   ///< Movimiento del campo respecto al anterior (RASA).
    std::optional<std::pair<double, double>> laser_colour;  ///< Color de láser usado (585MC).
};

/// Modo satélite. Mono → RASA; Bayer → 585MC, con la fase de `Frame::pixel_format`. Si cambia el tamaño, el formato o la
/// serie, se reinicia solo. Un fotograma vacío o cuyo tamaño no cuadra con sus píxeles da «sin candidata». No captura los
/// errores internos (falta de memoria, OpenCV): los recoge la barrera de `Pipeline`.
class SatelliteDetector final : public TargetDetector
{
public:
    explicit SatelliteDetector(SatelliteConfig config = {});
    ~SatelliteDetector() override;
    SatelliteDetector(const SatelliteDetector&) = delete;
    SatelliteDetector& operator=(const SatelliteDetector&) = delete;

    DetectionOutcome detect(const frame_source::Frame& frame, const ModeContext& context) override;
    void reset() noexcept override;

    const SatelliteDiagnostics& diagnostics() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}   // namespace degoras::core
