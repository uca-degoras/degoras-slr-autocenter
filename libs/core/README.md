# core
Núcleo de la aplicación: detección por modo, pipeline por fotograma, máquina de estados y sesión con su hilo. Sin
dependencia de Qt. `Pipeline::step` nunca lanza: devuelve siempre un resultado con estado.

Diseño: [arquitectura.md](../../docs/diseno/arquitectura.md) §4 a §7 y [estados.md](../../docs/diseno/estados.md).

## Contenido

| Cabecera (`degoras/core/`) | Qué es |
|---|---|
| `detector.hpp` | Interfaces `TargetDetector` (objetivo del modo) y `BeamDetector` (punta del haz, opcional) |
| `satellite_detector.hpp` | `SatelliteDetector`, el detector del modo satélite |
| `scripted_detector.hpp` | Detectores guionizados, para tests |
| `tracking_machine.hpp` | `TrackingMachine`: confirma, pierde y recupera el blanco |
| `pipeline.hpp` | `Pipeline`: lee un fotograma, detecta, convierte a arcsec y da un `FrameResult` |
| `session.hpp`, `result_sink.hpp` | `Session`: el pipeline en su propio hilo, y a quién entrega los resultados |

Todavía no hay detector de estrellas ni de haz. La GUI usa un detector vacío mientras no se le dé otro con
`GuiSessionController::setDetectorFactory`.

## Modo satélite: `SatelliteDetector`

Elige el método según `Frame::pixel_format`:

| Imagen | Cámara | Método |
|---|---|---|
| `Mono` | RASA (ASI2600MM) | Objetos compactos sobre la mediana temporal, quitando antes el haz |
| Bayer, cualquiera de las cuatro fases | 585MC | Separa por color la luz blanca del satélite y la verde del láser |

Da una candidata, en píxeles del fotograma, o ninguna. **No confirma el blanco:** eso lo hace `TrackingMachine`. Sin
candidata quedan los primeros fotogramas de la serie (la ventana temporal se está llenando), los de centroide dudoso y
los que no se pueden procesar.

Recuerda los últimos fotogramas. El pipeline lo reinicia al abrir una serie y al atender un reinicio. El detector se
reinicia solo si cambian el tamaño, el formato o la serie.

Por qué estos métodos: [registro del 26/12](../../docs/experimentos/2026-12-26_deteccion_satelite.md). Comparación con
el prototipo y limitaciones: [registro del 02/01](../../docs/experimentos/2027-01-02_modo_satelite_cpp.md).

### Ejemplo

```cpp
#include <chrono>
#include <memory>
#include <utility>

#include "degoras/core/pipeline.hpp"
#include "degoras/core/satellite_detector.hpp"

namespace core = degoras::core;
namespace tracking = degoras::tracking;

frame_source::PngSequenceConfig series;
series.directory = "carpeta/de/la/serie";
series.frame_period = std::chrono::milliseconds(285);

core::PipelineConfig config;
config.source = std::make_unique<frame_source::PngSequenceSource>(series);
config.detector = std::make_unique<core::SatelliteDetector>();   // valores del prototipo
config.mode = tracking::Mode::Satellite;
config.params = tracking::Params::defaults(config.mode);         // M = 5, N = 10

const auto loaded = degoras::calibration::CalibrationSet::load_file("config/calibration.json");
if (loaded.set) config.calibration = *loaded.set;                // sin calibración, solo píxeles

core::Pipeline pipeline(std::move(config));
for (;;)
{
    const degoras::result::FrameResult r = pipeline.step();
    if (r.session_state != tracking::SessionState::Running) break;
    // r.track_state, r.vector, r.warnings...
}
```

**Hay que poner `mode` y `params`.** Por defecto los dos son los del modo estrellas (M = 3, N = 5).

### Configuración

`SatelliteDetector` recibe un `SatelliteConfig` con dos partes, `rasa` y `mc585`. Lo que más se toca:

| Campo | Por defecto | Para qué |
|---|---|---|
| `rasa.search_x_px`, `rasa.search_y_px` | 3060, 2110 | Centro de búsqueda, en píxeles del **sensor completo**. Es una estimación, sin confirmar por el ROA |
| `rasa.search_radius` | 250 px | Distancia máxima a ese centro al adquirir |
| `rasa.k`, `rasa.k_beam` | 5, 7 | SNR mínima fuera y dentro del haz |
| `rasa.gate`, `rasa.gate_misses` | 8 px, 5 | Puerta de seguimiento, y fallos tras los que vuelve a buscar en toda la zona |
| `rasa.report_manoeuvre` | `true` | Avisar con `global_change` si el campo de estrellas da un salto |
| `rasa.hot_pixels` | vacío | Píxeles calientes (x, y) del sensor completo |
| `mc585.search_px` | vacío | Centro de búsqueda, en píxeles del **fotograma**. Vacío: el centro del diafragma de campo |
| `mc585.k` | 5 | SNR mínima |
| `mc585.estimate_laser_colour` | `true` | Estimar el color del láser en cada fotograma. Si no, usa `mc585.laser_colour` |

El resto está comentado en la cabecera. El detector no lee ficheros: el mapa de píxeles calientes lo carga quien lo
crea.

```cpp
core::SatelliteConfig satellite;
satellite.rasa.hot_pixels = {{3065, 2008}};
config.detector = std::make_unique<core::SatelliteDetector>(satellite);
```

`diagnostics()` da los datos del último fotograma (SNR, aciertos, centroide dudoso, color del láser...). Es para pruebas
y registro: no forma parte de la salida del producto.

## Añadir un detector de haz

En los modos estrellas y satélite el haz es secundario. Lo da un `BeamDetector`:

```cpp
class MiDetectorDeHaz final : public core::BeamDetector
{
public:
    std::optional<core::BeamDetection> detect(const frame_source::Frame& frame,
                                              const core::ModeContext& context) override;
    void reset() noexcept override;      // solo si recuerda fotogramas anteriores
};

config.beam_detector = std::make_unique<MiDetectorDeHaz>();
```

- Devuelve la punta del haz en píxeles del fotograma, o `std::nullopt` si no se ve.
- Su resultado solo va a `laser_beam`. Nunca cambia el estado del objetivo.
- Si lanza o da una posición no finita, cuenta como «haz no visto» y deja un aviso. No debería lanzar.
- Si está puesto, manda él: se ignora `DetectionOutcome::beam`.
- **En modo haz no se ejecuta.** Allí el objetivo es el propio haz y lo da el `TargetDetector` del modo, que rellena
  también `DetectionOutcome::beam`. Ese detector puede usar por dentro el mismo `BeamDetector`.

## Tests

```
ctest --test-dir <build> -R "Tracking|Pipeline|Session|Satellite" --output-on-failure
```

Los del modo satélite comparan con valores del prototipo de Python, guardados en `tests/data/satelite`.
