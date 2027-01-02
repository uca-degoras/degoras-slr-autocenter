# Arquitectura de módulos y dependencias

**Estado:** en revisión (redactado el 04/12/2026; actualizado el 18/12/2026) · **Autores del diseño:** Guille, con Juan · **Revisores:** Javi y Dani
**Issue:** «Arquitectura de módulos y dependencias» (issue 6 de `docs/plan-issues.md`; #19 en GitHub), milestone *Fase 1 – Contratos*.
**Requisitos que cubre:** `docs/contexto_proyecto.md` §5 (una aplicación con tres modos; Qt solo en la interfaz; ~100 ms por fotograma; pérdida de blanco sin excepciones) y §8 (los nueve módulos).
**Depende de:** los contratos de `fuente_fotogramas.md`, `calibracion.md` y `estados.md` (issues 1, 3 y 4). El contrato de estados (issue 4) está aprobado (`estados.md`, PR #13 del repositorio oficial). El contrato de salida (issue 2) está aprobado (`contrato_salida.md`, PR #32 del repositorio oficial). El contrato de señales externas (issue 5) está aprobado (`senales_externas.md`, PR #69 del repositorio oficial) y el del modo estrellas (issue 8) también (`modo_estrellas.md`, PR #41).

## Cómo leer este documento

Cada decisión lleva una etiqueta, según `docs/diseno/README.md` («Etiquetas de decisión»):

- **[Decidido]**: lo ha decidido Juan de forma explícita. Aquí solo se usa para lo que ya figura así en los contratos; se cita dónde.
- **[Propuesta]**: no lo ha decidido Juan. Es una propuesta con su justificación, pendiente de revisión.
- **SUPUESTO**: depende de algo no confirmado por el ROA o no comprobado en el entorno. Se resuelve con la pregunta o la prueba indicada.
- **Requisito (ROA, fecha)**: lo ha pedido o respondido el ROA en esa fecha; se respeta y no se discute aquí.

Lo que viene del contexto del proyecto sin etiqueta se cita como «(contexto §n)» y se trata como **requisito**: no se discute aquí, se respeta.

Todo el código de este documento son firmas y esquemas en C++20, sin implementación y sin compilar. Los nombres son provisionales.

---

## 1. Alcance y fuentes

**Qué cubre.** Los módulos de la aplicación, de qué depende cada uno, qué hilo ejecuta cada parte, cómo encajan `libs/dpot` y faster-astap, qué implican las licencias y cómo se organizan las carpetas y CMake.

**Qué no cubre.** El formato del resultado y del JSON (issue 2, `contrato_salida.md`), la señal de montura (issue 5), el diseño del modo estrellas (issue 8) y el cálculo de Az/El con SuperNOVAS (issue 17), la interfaz gráfica (issue 9) ni los algoritmos de detección (issues 14 y 15). Aquí solo se fija dónde viven y cómo se conectan.

**Fuentes, por orden de autoridad:**

| Fuente | Qué se toma de ella |
|---|---|
| `docs/contexto_proyecto.md` §5, §6 y §8 | Requisitos, flujo y lista de módulos |
| `docs/contexto_proyecto.md` §4, §7 y §9 | `dpot`, entorno y SuperNOVAS |
| `docs/diseno/fuente_fotogramas.md` | Interfaz de lectura, `PacedSource`, política de descarte |
| `docs/diseno/calibracion.md` | `calibration::bind`, `to_sky`, `to_deviation` (`Deviation`) y sus estados |
| `docs/diseno/estados.md` | Máquina de estados y qué recibe y devuelve cada paso |
| `docs/plan-issues.md` | Qué issue implementa cada módulo |
| `CMakeLists.txt` y `libs/dpot/CMakeLists.txt` | Estado actual del sistema de compilación (§9) |

---

## 2. Módulos

Los nueve de contexto §8, más la separación de `frame_source` en dos targets (D2). «Depende de» solo cuenta nuestras dependencias; las externas están en §10.

| # | Módulo (contexto §8) | Responsabilidad | Target CMake **[Propuesta]** | Depende de | Qué expone |
|---|---|---|---|---|---|
| 1 | `libs/dpot` | Librería del ROA: detección, medida, plate solving, modelo de cámara, Az/El aproximados. **Sin modificar** (contexto §4) | `DegorasOpticalTracking` (el suyo) | — (solo `Threads`; faster-astap y stb son `PRIVATE` en el `target_link_libraries` de `DegorasOpticalTracking`, `libs/dpot/CMakeLists.txt`) | `dpot::common`, `io`, `catalog`, `detection`, `wcs`, `measure`, `solve`, `pointing` |
| 2a | `libs/frame_source` (interfaz) | `Frame`, `SeriesInfo`, `ReadResult`, `FrameSource`, `SkippableFrameSource` (`fuente_fotogramas.md` §2 y §4) | `degoras_frame_source_api` | `dpot` (`common`), OpenCV (`Frame::view()` devuelve `cv::Mat`, `fuente_fotogramas.md` §2.2) | Tipos y la interfaz abstracta |
| 2b | `libs/frame_source` (implementaciones) | `PngSequenceSource`, `MemoryFrameSource`, `PacedSource`; más adelante vídeo y DegorasZwoASI (`fuente_fotogramas.md` §6) | `degoras_frame_source` | 2a, `dpot` (`io`) | Fábricas y clases concretas |
| 3 | `libs/calibration` | Parámetros por cámara desde JSON, punto de referencia, px → arcsec (`calibracion.md` §1) | `degoras_calibration` | 2a (`SeriesInfo` en `bind`, `calibracion.md` §11), `dpot` (`pointing`) | `CalibrationSet`, `bind`, `to_sky`, `to_deviation`, `calibration_bound` |
| 4 | `libs/core` | Preprocesado, detección por modo, centroide, estabilidad y máquina de estados; devuelve siempre un resultado con estado (contexto §8.4) | `degoras_core` | 2a, 3, 5, 6, 7, `dpot` (`detection`, `measure`) | `Pipeline`, `Session`, `FrameOutput` (§4 y §6) |
| 5 | `libs/astrometry` | Plate solving (faster-astap vía `dpot`) y Az/El observados con SuperNOVAS (contexto §8.5 y §9) | `degoras_astrometry` | `dpot` (`solve`, `wcs`, `catalog`, `pointing`), SuperNOVAS | `PlateSolver`, `observed_azel` |
| 6 | `libs/mount_signal` | **Señales externas** (contexto §8.6): la señal «montura en tránsito» (hoy simulada o manual) y, en el futuro, `laser_firing` (`estados.md` §6.4), con una interfaz análoga **[Propuesta]** | `degoras_mount_signal` | 7 (`tracking::MountSignalStatus`, D7) | `MountSignal`, que devuelve `tracking::MountSignalStatus` y si el enlace se dio por perdido. `LaserFiring` (cuando exista) devolverá su propio tipo de estado, `tracking::LaserFiringStatus`, junto a `MountSignalStatus` y también declarado en `result` (tipo aprobado en `contrato_salida.md`; valores **[Propuesta]**, `senales_externas.md` §4) |
| 7 | `libs/result` | Estructura de salida y serialización a JSON (contexto §8.7); declara los tipos de estado del seguimiento (D7) | `degoras_result` | 2a, 3 (tipos que aparecen en el resultado), nlohmann-json | `result::FrameResult`, `tracking::TrackState`, `MountSignalStatus`, `LaserFiringStatus`, `StepResult`… (espacio `tracking`, `estados.md` §11), `to_json`. Declara también los tipos serializables del contrato de salida (`VectorOutput`, `ReferenceOutput`, `LaserBeamOutput`, `StarDetection`, `TargetMetrics`; `contrato_salida.md` §2, PR #32 del repositorio oficial) |
| 8 | `apps/gui` | Vídeo, overlay y etiquetas; procesado en otro hilo (contexto §8.8) | `degoras_gui` (ejecutable) | 2b, 3, 4, 5, 6, 7, **Qt 6** | La aplicación |
| 9 | `apps/cli` + tests | Procesar series sin GUI y volcar CSV/JSON (contexto §8.9) | `degoras_cli` (ejecutable); tests en §9 | 2b, 3, 4, 5, 6, 7 | La herramienta de línea de órdenes |

**Notas.**

- **`dpot` y SuperNOVAS «solo los usan los módulos que los necesitan» [Propuesta, D5 y D6].** `dpot` lo usan `frame_source` (tipo `Frame`, `io::loadFrame`, `io::captureTime`; `fuente_fotogramas.md` §1), `calibration` (`CameraModel`, `frameToMount`; `calibracion.md` §11), `astrometry` (`solve`, `wcs`, `catalog`, `pointing`) y `core` (`detection`, `measure`). SuperNOVAS solo `astrometry` (contexto §9 pide SuperNOVAS en lugar de `pointing/horizon.h`).
- **faster-astap no se enlaza directamente [Propuesta, D5].** `dpot` lo enlaza en privado y solo se alcanza por `solve/solver.h` (`target_link_libraries` de `DegorasOpticalTracking` en `libs/dpot/CMakeLists.txt`; `libs/dpot/docs/02_arquitectura.md` §2). Ningún target nuestro hace `target_link_libraries(... faster_astap)`.
- **`result` y los tipos de estado [Decidido, D7].** `estados.md` §11 define los tipos del seguimiento (`TrackState`, `LostCause`, `Counters`, `Transition`, `StepInput`, `StepResult`…) en el espacio `tracking`, junto a la máquina, y dice que la forma exacta de los campos la fija el contrato de salida (`estados.md` §2.2, issue 2). Si esos tipos vivieran en `core` y `result` los necesitara, habría un ciclo (`core` produce `result`). Se propone que **vivan en el target `result` conservando el espacio de nombres `tracking`**: las cabeceras de `libs/result` declaran `tracking::TrackState`, `SessionState`, `Mode`, `MountSignalStatus`, `LaserFiringStatus` (valores **[Propuesta]**), `Freshness`, `InputStatus`, `LostCause`, `JumpCheck`, `UnstableCause`, `ResetReason`, `Counters`, `Transition`, `Candidate`, `StepInput`, `TrackedVector` y `StepResult`; `libs/core` conserva `tracking::Params` y `tracking::TrackingMachine` (la lógica). Así **no cambia ni un nombre del contrato de estados**; solo se dice en qué target se declara cada cosa. Un espacio de nombres puede repartirse entre dos targets sin problema. `Candidate` y `TrackedVector` llevan un `calibration::Deviation` (`calibracion.md` §11), así que `result` incluye esa cabecera de `calibration`: la dependencia `result` → `calibration` de la fila 7 de §2 ya lo cubre, y `calibration` no depende de `result`. `MountSignalStatus` (que `estados.md` §11 también declara en `tracking`) se declara igualmente en `result`, y **`mount_signal` lo usa desde ahí**: es `mount_signal` quien depende de `result`, y `result` no depende de `mount_signal`. Lo mismo para `tracking::LaserFiringStatus` (valores **[Propuesta]**): va en el espacio `tracking`, como `MountSignalStatus`, y ambos en el target `result`. El contrato de salida lo usa en `FrameResult` con los valores **[Propuesta]** `NotConfigured`, `Inactive` y `Active` (`senales_externas.md` §4). La forma de leer la señal está en `senales_externas.md` (issue 5, aprobado).
- **`mount_signal` es el módulo de señales externas [Propuesta], como en `senales_externas.md` §2.3, y depende solo de `result` [Decidido, D7].** Es un módulo pequeño: la forma de leer cada señal y un estado (`NotConfigured`, `Inactive`, `Active`; `estados.md` §6 y §11), cuyo tipo `tracking::MountSignalStatus` declara `result`. Además aplica `mount_link_timeout` y devuelve si el enlace se dio por perdido (`estados.md` §6.2). Hoy contiene solo la señal de montura; `laser_firing` (`estados.md` §6.4) se añadirá con una **interfaz análoga** y sin cambiar el nombre del módulo ni sus dependencias. `core` solo necesita el valor.

---

## 3. Diagrama de dependencias

Una flecha `A --> B` significa «A depende de B».

```mermaid
flowchart TB
    subgraph APPS["apps (ejecutables)"]
        GUI["apps/gui<br/>degoras_gui"]
        CLI["apps/cli<br/>degoras_cli"]
    end

    subgraph LIBS["libs (sin Qt)"]
        CORE["core<br/>Pipeline · Session · máquina de estados"]
        RES["result<br/>FrameResult · JSON"]
        AST["astrometry<br/>PlateSolver · Az/El"]
        CAL["calibration<br/>bind · to_sky · to_deviation"]
        MNT["mount_signal<br/>señales externas"]
        FSI["frame_source_api<br/>FrameSource · Frame · SeriesInfo"]
        FSS["frame_source<br/>Png · Memory · Paced"]
    end

    subgraph ROA["libs/dpot (ROA, sin modificar)"]
        DPOT["DegorasOpticalTracking<br/>common · io · detection · measure<br/>wcs · solve · pointing · catalog"]
        FA["faster-astap (MPL-2.0)<br/>privado dentro de dpot"]
    end

    subgraph EXT["Externas (vcpkg)"]
        QT["Qt 6"]
        OCV["OpenCV 4"]
        NJ["nlohmann-json"]
        SN["SuperNOVAS"]
    end

    GUI --> QT
    GUI --> FSS & CORE & RES & AST & CAL & MNT
    CLI --> FSS & CORE & RES & AST & CAL & MNT

    CORE --> FSI & CAL & AST & MNT & RES
    CORE --> DPOT & OCV
    RES --> FSI & CAL & NJ
    MNT --> RES
    AST --> DPOT & SN
    CAL --> FSI & DPOT & NJ
    FSS --> FSI & DPOT
    FSI --> DPOT
    FSI --> OCV
    DPOT --> FA
```

**Reglas** (las de §2 hechas comprobables):

1. **Solo hacia abajo [Propuesta, D3].** Orden de niveles: apps → `core` → (`astrometry`, `mount_signal`) → `result` → `calibration` → `frame_source_api` / `frame_source` → `dpot`. Ningún módulo incluye cabeceras de un nivel superior ni de uno del mismo nivel que no figure en la tabla de §2.
2. **Qt solo en `apps/gui` (contexto §5 y §8).** Ninguna `libs/*` ni `apps/cli` incluye `<Q...>` ni enlaza `Qt6::*`.
3. **`core` no depende de `gui` ni de una fuente concreta [Propuesta, D2].** Solo de `frame_source_api`: recibe `ReadResult` y no sabe si viene de PNG, memoria o cámara. Las implementaciones (`degoras_frame_source`) las componen las aplicaciones.
4. **`dpot` no depende de nada nuestro.** Es del ROA y se integra sin modificar (contexto §4).
5. **`dpot` y SuperNOVAS** según §2 (notas).
6. **Se comprueba, no se confía [Propuesta, D3].** `dpot` ya lo hace con `UT_LayerRules` (`add_test(NAME UT_LayerRules …)` en `libs/dpot/testing/CMakeLists.txt`, y `cmake/dp_check_layers.cmake`). Se propone un test equivalente, `UT_ArchitectureRules`, que lea los `#include` de cada módulo y falle si aparece una dependencia no permitida (incluida cualquier `<Q...>` fuera de `apps/gui`).

**`frame_source_api` depende de OpenCV, al menos en cabeceras.** `Frame` está en la interfaz (`fuente_fotogramas.md` §2.2) y su miembro `view()` devuelve un `cv::Mat` **[Decidido, `fuente_fotogramas.md` §2.2]**. No se cambia el contrato de la fuente: se acepta la consecuencia. Los módulos que enlazan `frame_source_api` (`calibration`, `result`, `mount_signal` por `result`, `core` y las aplicaciones) reciben OpenCV de forma transitiva aunque no lo usen directamente.

---

## 4. Flujo de un fotograma

Es el flujo de contexto §6 (estabilidad, preprocesado, detección y centroide, desvío, haz, salida) repartido por módulos. Los estados y sus transiciones están en `estados.md`; aquí solo se dice quién llama a quién.

```mermaid
flowchart LR
    S["FrameSource<br/>(Paced)"] -->|ReadResult| P["core::Pipeline.step"]
    M["mount_signal<br/>señales externas"] -->|MountSignalStatus, mount_link_lost| P
    C["calibration<br/>BoundCalibration"] -->|escala, referencia| P
    A["astrometry<br/>PlateSolver"] -->|WCS / Az-El| P
    P -->|FrameResult| R["result"]
    R --> G["gui: etiquetas y overlay"]
    R --> L["cli: CSV / JSON"]
```

**Un paso, en orden [Propuesta, D8]:**

1. **Lectura.** El hilo de procesado llama a `source.read(timeout)` (`fuente_fotogramas.md` §4, solo *pull* **[Decidido]**). Devuelve `ReadResult` con `ReadStatus` (`Ok`, `Corrupt`, `Timeout`, `EndOfSource`, `Fatal`) y, con `Ok`, el `Frame`.
2. **Entradas de contexto.** `core` pregunta a `mount_signal` por su estado y toma de `calibration` la calibración ya unida a la serie (`BoundCalibration`, resultado de `bind(set, series_info, opciones)`; `calibracion.md` §11).
3. **Estabilidad y preprocesado.** Fondo, ruido, máscara del diafragma, saturación en bruto, emborronamiento y cambio global (contexto §6, puntos 1 y 2; `estados.md` §5).
4. **Detección y centroide**, según el modo (§5 de este documento). Produce «candidata o ninguna» (`estados.md` §2 **[Decidido]**).
5. **Máquina de estados.** `core` construye el `StepInput` de `estados.md` §11 y llama a `TrackingMachine::step`, que es una función de transición pura, sin reloj ni hilos **[Decidido, D17 de `estados.md`]**. La candidata lleva el `calibration::Deviation` que `core` obtiene de `calibration` (`to_deviation`; `calibracion.md` §11): la máquina nunca convierte. Si cambia la referencia o la calibración, `core` recalcula el desvío del vector retenido y se lo pasa con `TrackingMachine::rebind` (`estados.md` §11 y §9.2) **[Propuesta]**.
6. **Desvío.** Con la escala y la referencia de `calibration`, `to_deviation` (que llama a `to_sky`) convierte los píxeles a arcsec (`calibracion.md` §2.2 y §11). Sin elevación no se publica dAz (`calibracion.md` §8.2). El aviso `far_from_center` lo evalúa `result` comparando con el umbral los arcsec que ya trae `calibration::Deviation`; no convierte nada (`contrato_salida.md` §1, punto 4; `calibracion.md` §8.4) **[Propuesta]**.
7. **Resultado.** `core` devuelve un `FrameResult` (estado, causa, vector con frescura, avisos; los campos están en `contrato_salida.md`, aprobado, issue 2; PR #32 del oficial). `core::Session` lo entrega al consumidor junto con el fotograma que lo originó, en un `FrameOutput` (§6.2).

**Dónde entra `astrometry`.** Solo en modo estrellas: el plate solving identifica la estrella principal y da la WCS; el Az/El observado usa SuperNOVAS (contexto §5 y §9). **[Propuesta]** Se ejecuta en el hilo de procesado, pero no en cada fotograma: solo al buscar la placa o al perderla. Es una consecuencia del requisito de ~100 ms por fotograma con 4–5 s de arranque aceptables (contexto §5), no un requisito en sí. `Searching` puede depender del plate solving (`estados.md` §10). Por eso `astrometry` se llama desde `core` a través de una interfaz (`PlateSolver`) que los tests sustituyen por un doble [Propuesta, D8]. El satélite trabaja relativo a la referencia y no la necesita (contexto §5).

**Dónde entra `dpot` en este flujo:** `io::loadFrame`/`io::captureTime` (paso 1, dentro de `frame_source`), `detection::detectStars` y `measure::measureStar` (paso 4, dentro de `core`), `solve::Solver` y `wcs` (dentro de `astrometry`), `pointing::CameraModel` (dentro de `calibration`). Ningún otro módulo toca `dpot` directamente.

---

## 5. Los tres modos sobre el mismo `core`

**Qué está decidido.** Una sola máquina de estados con parámetros por modo; los tres modos son **excluyentes** en cuanto a objetivo principal; en modo satélite o estrellas el haz es una **detección secundaria** que no cambia el estado del objetivo **[Decidido, D13 de `estados.md`]**. Cambiar de modo reinicia a `Searching` con el motivo `ModeChange` **[Decidido, `estados.md` §9.1]**. El tipo `Mode { Stars, Satellite, Beam }` ya está en `estados.md` §11.

### 5.1 Qué comparten y qué no **[Propuesta, D13]**

| Parte | Estrellas | Satélite | Haz láser |
|---|---|---|---|
| Lectura, calibración, preprocesado, estabilidad, máquina de estados, resultado, JSON | **Compartido** | **Compartido** | **Compartido** |
| Objetivo | La estrella principal: fuente quieta respecto al cielo | El satélite: cruza el campo, medido relativo a la referencia (contexto §5) | El haz, cuando es el modo elegido; no siempre se verá (contexto §5) |
| Detección | `dpot` (`detectStars`, `measureStar`) sobre la posición que predice la WCS | **[Propuesta]** Un método por cámara: objetos compactos sobre la mediana temporal en la RASA y separación por color en la 585MC (`SatelliteDetector`, §5.2; prototipo de la issue 14). No usa `detection/blobs.h` de `dpot` (motivo en `docs/experimentos/2027-01-02_modo_satelite_cpp.md`) | Canal verde en la 585MC; forma o diferencia temporal en la 2600MM (contexto §5; prototipo de la issue 15) |
| Plate solving | **Sí** (`astrometry`) | No hace falta | No |
| Az/El observados (SuperNOVAS) | **Sí** (contexto §9) | No (relativo a la referencia). Para dAz se usa la elevación de `calibracion.md` §8.1 | No |
| Parámetros de la máquina | M y N pequeños (3 y 5) | M y N mayores (5 y 10); desde `Lost` solo se vuelve a `Tracking` por M confirmaciones (`estados.md` §4.1); no hay vuelta automática a `Searching` (§4.4) | M = 3; `lose_frames` sin límite: no se declara `Lost` por no ver el haz (Requisito (ROA, 05/12); `estados.md` §4.5 y §7.5). Sí puede acabar en `Lost` por `UnstableTimeout` (`estados.md` §7.5) |

Los parámetros son los de `estados.md` §4.5 (valores **SUPUESTO**, a validar con datos reales); las diferencias por modo, las de `estados.md` §10.

### 5.2 Cómo se selecciona el modo **[Propuesta, D13]**

- **Una estrategia por modo detrás de una interfaz común.** `core` define

      class TargetDetector {                 // una implementación por modo
      public:
          virtual ~TargetDetector() = default;
          virtual DetectionOutcome detect(const frame_source::Frame&, const ModeContext&) = 0;   // sin noexcept
          virtual void reset() noexcept {}   // olvida lo aprendido de fotogramas anteriores
      };

  `DetectionOutcome` es «candidata o ninguna» más los indicadores de emborronamiento y cambio global que consume `StepInput`. `ModeContext` lleva lo que cada modo necesita (la WCS en estrellas, nada más en satélite).
  **`detect` no es `noexcept` [Decidido, 24/12/2026].** Un detector real usa OpenCV y `dpot`, que pueden lanzar. Una función `noexcept` que lanza llama a `std::terminate` y cerraría la aplicación, que es justo lo que el requisito de §7 prohíbe. La barrera la pone el pipeline: un `try/catch` alrededor de la llamada al detector, de modo que una excepción equivale a «sin candidata» y deja un aviso en `warnings`, en línea con la barrera común de §7. Los detectores propios deben seguir sin lanzar. Por ahora el detector recibe el `Frame` y un `ModeContext` que solo lleva el modo; la firma se ampliará con el fotograma preprocesado y la WCS en las issues 19 y 20.
  **Memoria de los detectores [Propuesta].** Un detector puede recordar fotogramas anteriores (una ventana temporal, la zona de búsqueda). `reset()` borra esa memoria, no la configuración. El pipeline lo llama en el hilo que da los pasos: en cada apertura correcta y al atender un reinicio (`estados.md` §9.1), antes de detectar en ese paso. Los detectores sin memoria no tienen que implementarlo.
  **Indicadores sin candidata [Propuesta].** El pipeline pasa a la máquina el emborronamiento y el cambio global siempre que se haya ejecutado el detector, también si no da candidata. La máquina hoy solo los usa si hay candidata: sin ella aplica la fila 3 de `estados.md` §8 (en `Tracking`, un fallo), así que de momento no cambia ningún resultado.
- **Detector del modo satélite [Propuesta].** Es `SatelliteDetector` (`degoras/core/satellite_detector.hpp`), un `TargetDetector` que elige el método por `Frame::pixel_format`: monocromo, RASA; mosaico Bayer, 585MC.
  - Recibe el `Frame` tal cual: no ha necesitado un fotograma preprocesado ni ampliar `ModeContext`.
  - Recuerda una ventana de fotogramas y la última posición, para elegir siempre el mismo objeto. Confirmar y dar por perdido el blanco sigue siendo de la `TrackingMachine`.
  - Un centroide dudoso es «sin candidata».
  - En la RASA, un salto del campo de estrellas se trata como maniobra: no da candidata y avisa con `global_change`.
  - En la RASA localiza el haz como paso interno, para quitarlo de la imagen. No lo publica: la punta la da el `BeamDetector`.
- **El haz secundario** es un segundo `BeamDetector` opcional, que añade su detección a la salida. **[Propuesta]** El haz se procesa fuera de la máquina de estados, porque nunca cambia el estado (`estados.md` §10). **[Propuesta]** Está implementado así:

      class BeamDetector {                   // opcional: PipelineConfig::beam_detector
      public:
          virtual ~BeamDetector() = default;
          virtual std::optional<BeamDetection> detect(const frame_source::Frame&, const ModeContext&) = 0;   // sin noexcept
          virtual void reset() noexcept {}
      };

  - Se ejecuta en los modos estrellas y satélite con cada fotograma utilizable, después del detector del objetivo. Su resultado (la punta, o nada si el haz no se ve) solo va a `laser_beam` (`contrato_salida.md` §2).
  - **En modo haz no se ejecuta.** El objetivo ya es el haz y lo da el `TargetDetector` de ese modo, que rellena también `DetectionOutcome::beam`. Con dos medidas del mismo haz, la salida podría decir `Tracking` y «haz no visto» a la vez, o dar como corrección la diferencia entre los dos detectores. El `TargetDetector` del modo haz puede envolver el mismo `BeamDetector`.
  - Tiene su propia barrera: una excepción o una punta no finita equivalen a «haz no visto», dejan un aviso y no afectan al objetivo.
  - **Precedencia.** Con un `BeamDetector` configurado manda él, aunque no vea el haz o falle, y `DetectionOutcome::beam` se ignora: con dos fuentes, la punta podría saltar de una a otra entre fotogramas. Sin él, se publica `DetectionOutcome::beam`, como hasta ahora.
  - El detector real del haz queda pendiente (issue 20).
- **Selección.** El modo se elige **al empezar la sesión**: en la CLI con un argumento (`--mode stars|satellite|beam`), en la GUI con un selector. Cambiarlo durante la sesión es un reinicio (`ModeChange`), no un cambio en caliente.
- **Por qué no tres programas.** Es la propuesta de Ángel, «lo más elegante»: requisito (contexto §5). Además, la tabla anterior muestra que casi todo el flujo (lectura, calibración, preprocesado, estabilidad, máquina de estados, resultado y JSON) es común, y las pruebas de la máquina valen para los tres.

---

## 6. Hilos

Solo `std::thread`, `std::mutex`, `std::condition_variable` y `std::atomic` **[Propuesta, D9]**: no hay dependencias nuevas.

### 6.1 Qué ejecuta cada hilo

| Hilo | Qué hace | Quién lo crea |
|---|---|---|
| **Procesado** | Bucle: `source.read()` → `Pipeline::step` → entrega del resultado | `core::Session` |
| **GUI** | Bucle de eventos de Qt: pinta el último resultado; nunca lee de la fuente ni llama a `core` | `apps/gui` |
| **Lectura anticipada** (interna) | Mejora posible, **no implementada** en el `PngSequenceSource` actual (PR #56): decodificaría el siguiente PNG mientras se procesa el actual, dentro de la fuente y sin cambiar la interfaz **[Propuesta, D18]** (§6.5) | `PngSequenceSource` |

**Dónde queda el «hilo de lectura».** `fuente_fotogramas.md` ya decide que solo hay *pull* en esta fase: «el hilo de procesado llama a `read()`; la GUI nunca lee de la fuente» (§4 **[Decidido]**), que hay un solo consumidor (§7) y que en `Fast` la lectura por *pull* aplica contrapresión, de modo que no se forma cola (§5 **[Decidido]**). `PacedSource` hace su espera y su descarte **dentro de `read()`**, en el hilo de procesado (§4 **[Decidido]**). Por tanto, con ficheros hay **dos hilos de la aplicación**: el que lee y procesa, y la GUI. El coste de leer un PNG (§6.5) se podría mitigar con un hilo **interno** de `PngSequenceSource` (mejora futura), que no cambiaría esa interfaz.

Un hilo de captura aparte con la cámara real (DegorasZwoASI) (§11, pregunta 2, respondida por el ROA el 13/12) vive **dentro de esa implementación de `FrameSource`**, con su cola acotada, sin cambiar la interfaz: «el adaptador con cola acotada se diseña al integrarla» **[Decidido, `fuente_fotogramas.md` §6.3 (adaptador) y §5 (capacidad de la cola)]**. Con ficheros se propondría lo mismo para `PngSequenceSource`, como mejora futura (§6.5). Un hilo de lectura separado **fuera** de la fuente, con una cola entre lectura y procesado, es la variante descartada (D9, alternativa A): obligaría a cambiar el contrato y rompe la contrapresión de `Fast`.

### 6.2 Cómo pasan los datos entre hilos

```mermaid
flowchart LR
    subgraph T1["Hilo de procesado (core::Session)"]
        RD["source.read()"] --> ST["Pipeline.step"] --> SK["sink(FrameOutput)"]
    end
    SK -->|"CLI: llamada directa"| OUT["CSV / JSON"]
    SK -->|"GUI: ranura única, mutex"| SL["slot latest-wins"]
    subgraph T2["Hilo de la GUI (Qt)"]
        SIG["señal Qt en cola"] --> PNT["pintar etiquetas y overlay"]
    end
    SL --> SIG
```

**Procesado → consumidor [Propuesta, D10].** `core` no conoce Qt. `core::Session` recibe un *sumidero* que `apps` implementan:

    struct FrameOutput {                       // declarado en core, no en result [Propuesta]
        std::shared_ptr<const frame_source::Frame> frame;
        result::FrameResult result;
    };
    class ResultSink {                         // interfaz; se llama en el hilo de procesado
    public:
        virtual ~ResultSink() = default;
        virtual void push(std::shared_ptr<const FrameOutput>) = 0;   // sin noexcept
    };

- **`ResultSink` es una interfaz y `push` puede lanzar [Decidido, 24/12/2026].** Es una interfaz y no una `std::function` para que cada sumidero (último gana, «guardarlo todo», CLI) tenga su propio estado; `core` ofrece además un `CallbackSink` que envuelve una función. Quien lo implementa (la GUI, la CLI) puede lanzar. Si `push` lanza, `Session` deja la sesión en `Failed` con un aviso, intenta publicar un último resultado y **para el procesado**: el sumidero es la salida, y sin él no tiene sentido seguir. `Failed` es un estado de la sesión, no un cierre del proceso. **Quien fija `Failed` por un fallo del sumidero es `Session`, no la máquina de estados**, porque ese fallo no es una entrada de la máquina (`estados.md` §2).
- **`FrameOutput` lleva el fotograma vacío en los pasos sin imagen [Decidido, 24/12/2026].** Con `Timeout`, `EndOfSource`, `Fatal` o un fotograma ilegible, `frame` es nulo y el consumidor debe comprobarlo.

- **CLI.** El sumidero escribe CSV/JSON en el propio hilo de procesado. No hay descartes: en `Fast` el procesado nunca descarta, para que los experimentos sean reproducibles (`fuente_fotogramas.md` §5 **[Decidido]**).
- **GUI.** El sumidero **no bloquea**: guarda el resultado en una **ranura única protegida por un `std::mutex`** (*latest-wins*) y avisa al hilo de Qt. El aviso es una señal Qt en cola (`QMetaObject::invokeMethod` con `Qt::QueuedConnection`, o una señal conectada entre hilos), que se escribe **solo en `apps/gui`**. Eso es todo lo que la GUI sabe del procesado.
- **Memoria.** La GUI retiene solo el último fotograma y su resultado; como mucho 2 fotogramas en memoria (el mostrado y el recién llegado) **[Decidido, `fuente_fotogramas.md` §5]**. El `FrameOutput` lleva el fotograma como `shared_ptr<const Frame>`, de modo que no se copian píxeles; `FrameResult` no lleva imagen, para que `result` solo contenga lo serializable **[Propuesta]**. La trayectoria del overlay guarda coordenadas, no fotogramas (misma sección, **[Propuesta]**).
- **Política de descartes.** La que ya fija `fuente_fotogramas.md` §4 y §5: `Fast` no descarta; `Realtime` descarta los intermedios **dentro de `PacedSource`** y lo cuenta en `SourceStats::dropped` **[Decidido]**. La ranura *latest-wins* de la GUI solo descarta **la presentación**, nunca el procesado.

**GUI → procesado.** Solo órdenes sin datos pesados: parar, cambiar de modo (reinicio), cambiar la referencia (`BindOptions::manual_reference`, `calibracion.md` §11). Se pasan por una cola de órdenes protegida con `std::mutex` que el bucle de procesado vacía entre fotogramas **[Propuesta]**: así `TrackingMachine` y `calibration` nunca se tocan desde dos hilos. **De cada clase de orden (`request_reset`, `set_bind_options`) se guarda solo la última y se aplica entre fotogramas; si hay de las dos clases a la vez, se aplica primero el cambio de calibración [Decidido, 24/12/2026].** Una parada pedida antes de `start()` se recuerda, aunque la apertura de la fuente borre la que tuviera la fuente **[Decidido, 24/12/2026]**.

### 6.3 Parada limpia **[Propuesta, D11]**

1. El usuario (GUI o CLI) llama a `Session::request_stop()`.
2. `request_stop()` activa un `std::atomic<bool>` y llama a `source.request_stop()`, que es seguro desde cualquier hilo y despierta un `read()` bloqueado, el cual devuelve `EndOfSource` (`fuente_fotogramas.md` §4 **[Decidido]**).
3. El bucle de procesado sale tras el fotograma en curso, publica un último resultado con `session = Finished` (`estados.md` §3.2 **[Decidido]**) y termina.
4. Quien llamó hace `Session::join()`. **No se usa `detach`.** El destructor de `Session` hace `request_stop()` y `join()`, y no se destruye la fuente antes de que el hilo haya terminado.
5. Después de `join()` no se vuelve a llamar al sumidero.

Si el procesado falla con un error que no puede manejar (una excepción del paso o del sumidero), el hilo no termina el proceso: la sesión queda en `Failed` con el motivo en un aviso y el procesado se detiene; ver §7 (barrera de excepciones) y §6.2 (`ResultSink`).

### 6.4 Otros hilos y presupuesto

- **`dpot` ya reparte trabajo entre hilos.** Los detectores recorren las filas con `parallelFor` sobre todos los hilos de hardware (`libs/dpot/includes/common/parallel.h`: `parallelFor` y `threadCount`). El hilo de procesado los despierta y espera; hay que medir cuánto compite eso con la GUI y con el ~100 ms por fotograma (contexto §5). **SUPUESTO:** se mide al implementar las issues 11 y 14.
- **El detector de satélite de la RASA usa un hilo más [Propuesta].** Mientras el hilo de procesado analiza la ventana, `std::async` busca las estrellas del campo en el fotograma completo. El detector espera ese resultado antes de devolver el suyo, así que no queda trabajo pendiente entre fotogramas y quien lo llama no ve el hilo. Si no se puede crear, el cálculo se hace en el de procesado (`libs/core/src/satellite/rasa.cpp`).
- **El plate solver no es seguro entre hilos.** «One solve at a time per Solver; open one per thread» (`libs/dpot/includes/solve/solver.h`, comentario de la clase `Solver`), y abrirlo cuesta segundos (el arranque de 4–5 s es aceptable, contexto §5). Se propone un único `PlateSolver` abierto al empezar la sesión y usado solo desde el hilo de procesado **[Propuesta]**.
- **Plate solving.** **[Propuesta]** Se ejecuta en el hilo de procesado, pero no en cada fotograma: solo al buscar la placa o al perderla. Es una consecuencia del requisito de ~100 ms por fotograma con 4–5 s de arranque aceptables (contexto §5), no un requisito en sí. Los 12–17 ms por imagen que da la documentación de `dpot` no están verificados (contexto §4). **Los medimos nosotros en la issue 16** (issue 16 de `docs/plan-issues.md`, «Compilación reproducible y verificación de `dpot`»; #29 en el oficial): su último criterio pide medir el tiempo de plate solving y anotarlo en el registro de experimentos. Si se confirman, cabe en el hilo de procesado. Si no, se añade un cuarto hilo «astrometría» con una cola de una posición, solo en modo estrellas. No se decide hasta tener esa medida; no es una pregunta para el ROA.


### 6.5 Riesgo: leer el PNG cuesta tanto como el presupuesto **[Propuesta, D18]**

**El riesgo.** Leer un PNG de 26 MP cuesta ~100 ms (contexto §4; `libs/dpot/docs/03_algoritmos_y_resultados.md`: «leer el PNG cuesta ~100 ms», frente a 12–17 ms de plate solving con la imagen ya en memoria, **SUPUESTO**, sin verificar). El presupuesto por fotograma es ~100 ms (contexto §5). Con el diseño de §6.1 la lectura y el procesado van **en el mismo hilo**, así que sus tiempos **se suman**:

| Modo de ritmo | Efecto |
|---|---|
| `Fast` | No se descarta nada (`fuente_fotogramas.md` §5 **[Decidido]**); solo se tarda más. Es aceptable para los experimentos, pero alarga cada serie. |
| `Realtime` | La cadencia baja: cuando una lectura y un procesado juntos superan el periodo, `PacedSource` salta más fotogramas y `SourceStats::dropped` crece (`fuente_fotogramas.md` §4 **[Decidido]**). Con PNG de 26 MP, el propio contrato ya avisa de que la decodificación puede superar el periodo y provocar descartes continuos (§4, salto sin `skip_to`). |

**Mitigación [Propuesta, D18]: lectura anticipada en un hilo interno de `PngSequenceSource`, sin cambiar la interfaz.** Estado actual: el `PngSequenceSource` fusionado en la PR #56 (issue 11) lee de forma síncrona dentro de `read()`, lo que equivale a `read_ahead` = 0. Esta mitigación no cambia nada de lo implementado: solo se abordará, en una issue nueva, si la medida de abajo lo justifica.

- Mientras el hilo de procesado trabaja con el fotograma *k*, un hilo **interno** de la fuente decodifica el *k+1*. Es la misma idea que la captura de DegorasZwoASI, que ya está decidido que viva dentro de su `FrameSource` (§6.1).
- La interfaz no cambia: `read()` sigue siendo *pull* de un solo consumidor y devuelve lo mismo y en el mismo orden (`fuente_fotogramas.md` §4 y §7).
- **Cola acotada de profundidad `read_ahead`** (0 = sin lectura anticipada, que es el comportamiento actual; el valor por defecto se decide con la medida de abajo). El límite mantiene la contrapresión de `Fast`: si el procesado es lento, el hilo interno se bloquea al llenarse la cola y no consume memoria sin tope. **Memoria:** un `Frame` de 6248×4176 con una muestra de 16 bits por píxel (`libs/dpot/docs/02_arquitectura.md` §3) ocupa unos 52 MB (cálculo propio: 26,1 MP × 2 B), así que cada posición de la cola cuesta eso.
- **Detalles que debería respetar una implementación futura** (issue nueva, no la 11, ya cerrada con la PR #56): `request_stop()` y `close()` paran y hacen `join` del hilo interno, y no se deja un `read()` bloqueado; `skip_to(k)` vacía la cola, porque los fotogramas anticipados ya no valen; las excepciones se capturan en la barrera de §7 y el fallo llega a `read()` como `Corrupt` o `Fatal`; y la lectura anticipada no cambia el recuento de `delivered`, `corrupt` ni `dropped`.
- **Qué no arregla.** Si la decodificación sola (~100 ms) supera el periodo del `Realtime`, seguirá habiendo descartes: la lectura anticipada solo solapa lectura y procesado. Por eso se mide antes de fiarse.

**Medida (se registra en `docs/experimentos/`).** La CLI vuelca por fotograma `read_ms` (tiempo dentro de `read()`, esperas incluidas) y `process_ms` (tiempo de `Pipeline::step`, **sin** la entrega al sumidero; **[Decidido, 24/12/2026]**), campos que se proponen añadir al formato de volcado de la issue 7. Cada entrada del registro anota media, percentil 95 y máximo de ambos, en `Fast` y en `Realtime`, con `read_ahead` = 0 y = 1, junto con `SourceStats::dropped`. La decisión de abordar la lectura anticipada y de su valor por defecto se toma con esos números, no antes.

---

## 7. Errores

Es un **requisito (contexto §5):** pérdida de blanco sin excepciones ni cierres; estado «perdido», último valor congelado. **Ningún módulo lanza excepciones hacia fuera [Decidido: `fuente_fotogramas.md` D6, `estados.md` §11 «ninguna función lanza»].**

**El mecanismo común que ya usan los contratos** es devolver el fallo **como dato**, con una marca de estado y un mensaje, y declarar las funciones `noexcept`:

| Módulo | Cómo informa del fallo | Dónde |
|---|---|---|
| `frame_source` | `OpenResult{ok, message, warnings}` y `ReadResult{status, message, warnings}` con cinco estados | `fuente_fotogramas.md` §4 |
| `calibration` | `LoadResult{set, errors, warnings}` y `CalibrationState`; `bind` y `to_sky` son `noexcept` | `calibracion.md` §11 |
| `core` | `StepResult` con `state`, `lost_cause`, `input` y `warnings`; `step` es `noexcept` | `estados.md` §2.2 y §11 |
| `dpot` (solver) | `SolveResult{status, wcs, message}`; `solve` es `noexcept` | `libs/dpot/includes/solve/solver.h` (`SolveResult` y `Solver::solve`) |

**Cómo se aplica a `astrometry` [Propuesta, D12].**

- Cada función devuelve un resultado con **estado, valor opcional y mensaje**, y es `noexcept`:

      enum class AstroStatus { Ok, NoSolution, NoDatabase, NoTime, BadInput, InternalError };
      struct SolveOutcome  { AstroStatus status; std::optional<dpot::wcs::Wcs> wcs; std::string message; };
      struct ObservedAzEl  { AstroStatus status; double az_rad, el_rad; std::string message; };

  `SolveOutcome` traduce `dpot::solve::Status` (que ya trae los códigos de salida de ASTAP: `Status` en `solve/solver.h`). Un fallo del solver es «sin identificar la estrella principal»: sin candidata, la máquina sigue en `Searching` (`estados.md` §4.1); en `Tracking` cuenta como fallo y tras N consecutivos pasa a `Lost` con causa `TargetNotFound` (`estados.md` §4.2). Nunca una excepción.
- **SuperNOVAS** es una API en C. Sus funciones devuelven `int`: 0 si van bien y distinto de 0 si hay error (`make_observer_on_surface`, `novas_set_time`, `novas_make_frame`, `novas_sky_pos` y `novas_app_to_hor`, comprobado en el fuente de la v1.8.0 el 13/12/2026). No abortan ni lanzan excepciones. `astrometry` convierte esos códigos en `AstroStatus`. Una elevación o un instante que no se pueda calcular se traduce en «sin dAz» (`calibracion.md` §8.2), no en un cierre. Nuestra compilación lleva cURL (el overlay depende de `curl`) y SuperNOVAS trae activada por defecto la descarga automática de EOP: si `dut1`, `xp` o `yp` llegan como NaN, hace una petición de red al IERS (`src/c99/iers.c`, `timescale.c` y `frames.c`). **[Propuesta]** `astrometry` desactiva la descarga al iniciarse (`novas_set_auto_fetch_eop(0)`), que es lo que garantiza que no haya peticiones de red en el hilo de procesado, y pasa siempre `dut1`, `xp` e `yp` finitos, interpolados de nuestra tabla. Con la descarga desactivada, un `xp` o `yp` NaN hace que `novas_make_frame` devuelva −1, pero un `dut1` NaN no da error en `novas_set_time` y se propaga como NaN al resultado (comprobado el 13/12/2026); por eso `astrometry` comprueba que los tres valores son finitos antes de llamar a SuperNOVAS y, si no lo son, devuelve `AstroStatus::BadInput` (si lo que falta es la hora del fotograma, `NoTime`).
- **Sin datos de refracción** (presión, temperatura, humedad) se usa la atmósfera estándar y se avisa en `warnings`; no es un error (contexto §9).

**Cómo se aplica a `mount_signal` [Propuesta, D12].**

- `MountSignal::read()` devuelve siempre un `MountSignalStatus` (`NotConfigured`, `Inactive`, `Active`; `estados.md` §6) y un indicador `mount_link_lost`: el fallo del enlace **es un estado**, no una excepción. Con la señal sin configurar se trata como `Inactive`. Un corte del enlace conserva el último valor recibido y se sigue procesando; si dura más de `mount_link_timeout` (1 s por defecto, **[Propuesta]**), se trata como `Inactive` y se marca `mount_link_lost` **[Propuesta]**. Es lo contrario del criterio anterior (enlace perdido como señal activa, por seguridad): el ROA solo habló de cortes de microsegundos (`estados.md` §6.2; Requisito (ROA, 05/12): los cortes serán de microsegundos y el algoritmo debe seguir). El temporizador es de `mount_signal`, con reloj inyectable en las pruebas.
- `LaserFiring` (futura, `estados.md` §6.4 **[Propuesta]**) sigue reglas análogas y solo informa: no cambia el estado del objetivo.
- El formato real de la señal sigue abierto (contexto §10): por eso la interfaz es una clase abstracta con una implementación simulada o manual hoy.

**Barrera común [Propuesta, D12].** Las excepciones que puedan nacer *dentro* (`std::bad_alloc`, una `nlohmann::json::exception` al leer un JSON de calibración, un error de OpenCV) se capturan en la frontera del módulo y se convierten en el estado de error correspondiente (por ejemplo, `LoadResult::errors`). Además, la función del hilo de procesado va envuelta en `try { … } catch (...)`: una excepción que escapara de un `std::thread` llama a `std::terminate`, que es justo el cierre que el contexto prohíbe. El `catch` publica un resultado con `session = Failed` y sale del bucle (`estados.md` §3.2).

---

## 8. Licencias

| Componente | Licencia | Fuente |
|---|---|---|
| Este repositorio | GPL-3.0-or-later; el texto de la GPL-3.0 está en `LICENSE` | Requisito (ROA, 18/11; contexto §5, «Licencia», y §12); `README.md` |
| `libs/dpot` | GPL-3.0-or-later (Degoras Project Team) | contexto §4 y §5 |
| faster-astap | MPL-2.0, **por fichero**; con un parche mínimo (`libs/dpot/thirdparty/patches/`) | Requisito (ROA, 18/11; contexto §5: «conservan su licencia MPL-2.0»); contexto §4; la cabecera de `libs/dpot/thirdparty/CMakeLists.txt` |
| stb | MIT o dominio público | `README.md`; contexto §4 |
| Catálogo de nombres IAU-CSN (en `dpot`) | Creative Commons **con atribución** al WG Star Names de la IAU | `README.md`; contexto §4 |
| OpenCV, Qt, nlohmann-json, spdlog, SuperNOVAS | No figuran en el repositorio. Solo afectan a la distribución de binarios | Pregunta 6 de §11, **para el equipo** (no para el ROA) |

**Requisito (ROA, 18/11/2026; contexto §5, «Licencia», y §12):** el repositorio va bajo GPL-3.0-or-later, como `dpot`, y los ficheros de faster-astap conservan MPL-2.0. Esto ya no es una pregunta.

**Qué implica al distribuir** (lectura de ingeniería, no jurídica; lo que va más allá de la decisión anterior es **SUPUESTO**, a confirmar por quien conozca las licencias):

1. **Nuestro código va en GPL-3.0-or-later** y el copyright a nombre de los autores; el ROA nos citará como colaboradores (contexto §5, Licencia). Al enlazar con `dpot` (GPL-3.0-or-later) el conjunto se distribuye como GPL-3.0-or-later.
2. **faster-astap conserva MPL-2.0 por fichero.** Es una licencia de copyleft débil: los ficheros de faster-astap, y los cambios que se les hagan, siguen bajo MPL-2.0 y su código fuente debe poder obtenerse; el resto del programa puede ir bajo otra licencia. Por eso:
   - Se conservan las cabeceras MPL y el `LICENSE` de `libs/dpot/thirdparty/faster-astap/` (en el árbol, algunos ficheros llevan la cabecera, como `include/astap/types.h`, y otros no, como `src/astro_math.cpp`; los cubre el `LICENSE` de la carpeta, **SUPUESTO** a confirmar).
   - Si alguien cambia un fichero de faster-astap, se anota (`libs/dpot/docs/02_arquitectura.md` §2).
   - **Nuestro código nuevo no se mezcla dentro de ficheros de faster-astap.** Va en ficheros propios, GPL (esto es una consecuencia de D5: `astrometry` solo habla con `solve/solver.h`).
3. **GPL-3.0-or-later y MPL-2.0 se pueden combinar.** MPL-2.0 permite que el software cubierto se distribuya combinado con una «licencia secundaria» como la GPL, salvo que lleve el aviso «Incompatible With Secondary Licenses». **Se comprobó que ningún fichero de `src/` ni `include/` de faster-astap lo lleva** (búsqueda de esa frase en la carpeta: 0 ficheros), así que la combinación es posible **[SUPUESTO: lectura del equipo, no asesoría legal]**.
4. **Al distribuir un binario** hay que ofrecer el código fuente completo correspondiente (GPL), incluir los textos de licencia (`LICENSE`, el de MPL-2.0, el de stb) y **citar al WG Star Names de la IAU** por el catálogo IAU-CSN (por ejemplo en `README.md` y en el «Acerca de» de la GUI **[Propuesta]**).
5. **Qt** se enlaza como biblioteca compartida y solo desde `apps/gui`. Acotarlo a un único ejecutable también acota las obligaciones de su licencia. **SUPUESTO:** Qt 6 se ofrece bajo LGPL-3.0 y GPL; se comprueba en la instalación de vcpkg y se anota en el README.

---

## 9. Estructura de carpetas y CMake

### 9.1 Estado actual (comprobado en `main` del 18/12/2026)

`CMakeLists.txt` (raíz), solo cinco instrucciones:

| Instrucción | Qué hace |
|---|---|
| `cmake_minimum_required(VERSION 3.31)` y `project(degoras_slr_autocenter LANGUAGES CXX)` | Versión de CMake y proyecto |
| `set(DPOT_DATA_DIR … CACHE PATH …)` | Carpeta con `databases/`, `images/` e `index/` que leen los tests `IT_*` de `dpot`; si faltan, salen *Skipped* |
| **`include(CTest)`** | Con el comentario «Llama a enable_testing() y define BUILD_TESTING, que usan las librerías para crear sus tests» (PR #56) |
| `add_subdirectory(libs/dpot)` | Integra la librería del ROA |
| `add_subdirectory(libs/frame_source)` | Integra nuestra librería, que ya tiene su `CMakeLists.txt` propio |

No se fija `CMAKE_CXX_STANDARD`. Existe `libs/frame_source/CMakeLists.txt` propio (PR #56), que registra sus tests dentro de `if(BUILD_TESTING)` con el `check.h` de `dpot` (`libs/dpot/testing/support`). No hay `CMakeLists.txt` de las demás librerías ni de `apps/*`.

`libs/dpot/CMakeLists.txt` (el del ROA, sin modificar):

| Instrucción | Qué hace |
|---|---|
| `option(DPOT_BUILD_TESTING … ON)` | Los tests se construyen por defecto |
| `set(CMAKE_CXX_STANDARD 17)` | C++17, en su propio ámbito |
| `if(DPOT_BUILD_TESTING) enable_testing()` | Activa CTest en su ámbito |
| `add_library(DegorasOpticalTracking STATIC …)` | La librería |
| `if(DPOT_BUILD_TESTING) add_subdirectory(testing)` | Incluye sus tests |
| `libs/dpot/testing/CMakeLists.txt`: `add_test(NAME ${_test_name} …)` y `add_test(NAME UT_LayerRules …)` | Un test por cada `UT_*`/`IT_*`, y el de reglas de capas |

**Lo que se observa.** `dpot` registra sus tests con `add_test` **aunque no sea el proyecto principal**: no hay ninguna comprobación de `PROJECT_IS_TOP_LEVEL` ni de `CMAKE_SOURCE_DIR`. Que `ctest` los vea desde la raíz depende de que la raíz llame a `enable_testing()` (hoy, a través de `include(CTest)`) **antes** de `add_subdirectory(libs/dpot)`, y lo hace (el `include(CTest)` de la raíz va antes del `add_subdirectory(libs/dpot)`). Por tanto, **con este `CMakeLists.txt` y una configuración reciente, `ctest` desde el directorio de compilación de la raíz debería listar los tests de `dpot`.**

**«Total Tests: 0» (un compañero lo ve).** No se ha podido reproducir, así que lo que sigue es **SUPUESTO**, en orden de probabilidad:

1. Se ejecuta `ctest` en un directorio de compilación que no es el de la raíz, o el proyecto se abrió desde `libs/dpot/CMakeLists.txt` (con sus propios *presets*, `libs/dpot/CMakePresets.json`) y no desde la raíz.
2. El directorio de compilación se configuró con `-DDPOT_BUILD_TESTING=OFF` (`option(DPOT_BUILD_TESTING …)`), o es anterior al `include(CTest)` de la raíz y no se reconfiguró.
3. Los ejecutables de test no se han compilado (`ctest` diría *Not Run*, no 0).

**Prueba de diagnóstico (para quien lo vea):** `ctest -N` desde la raíz del árbol de compilación y `cmake -LA . | grep DPOT_BUILD_TESTING`. Si `-N` da 0 con `DPOT_BUILD_TESTING=ON`, hay un error real y se anota como issue de la 16.

### 9.2 Propuesta de estructura **[Propuesta, D1, D15, D16]**

    CMakeLists.txt                 raíz: estándar, find_package comunes, include(CTest), add_subdirectory(...)
    libs/dpot/                     ROA, sin modificar
    libs/frame_source/             degoras_frame_source_api, degoras_frame_source; tests/ (UT_*, IT_* propios del módulo, data/ si hace falta)
    libs/calibration/              degoras_calibration; tests/ (UT_*, IT_* propios del módulo, data/ si hace falta)
    libs/mount_signal/             degoras_mount_signal; tests/ (UT_*, IT_* propios del módulo, data/ si hace falta)
    libs/astrometry/               degoras_astrometry; tests/ (UT_*, IT_* propios del módulo, data/ si hace falta)
    libs/result/                   degoras_result; tests/ (UT_*, IT_* propios del módulo, data/ si hace falta)
    libs/core/                     degoras_core; tests/ (UT_*, IT_* propios del módulo, data/ si hace falta)
    apps/gui/                      degoras_gui   (único find_package(Qt6))
    apps/cli/                      degoras_cli
    tests/                         CMakeLists.txt, integration/IT_*.cpp (entre varios módulos), support/check.h (común)
    tests/data/                    recortes reales y series sintéticas compartidos (ya existe, con README)
    prototypes/python/             experimentos; fuera de CMake

Esquema de la raíz:

    cmake_minimum_required(VERSION 3.31)
    project(degoras_slr_autocenter LANGUAGES CXX)

    # Sin CMAKE_CXX_STANDARD global: el estándar se fija por target, para no tocar el de dpot.
    # Cada módulo nuestro: target_compile_features(degoras_<módulo> PUBLIC cxx_std_20)
    #                      set_target_properties(degoras_<módulo> PROPERTIES CXX_EXTENSIONS OFF)

    set(DPOT_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}" CACHE PATH "...")   # como ahora
    include(CTest)                            # como ahora: define BUILD_TESTING (ON por defecto) y llama a enable_testing(); antes de cualquier add_subdirectory

    if(BUILD_TESTING)
      add_subdirectory(tests/support)         # degoras_test_support (check.h); antes de las librerías, que lo enlazan en sus tests
    endif()
    add_subdirectory(libs/dpot)
    add_subdirectory(libs/frame_source)  ...  add_subdirectory(libs/core)   # cada una registra sus tests/ (UT_*, IT_*) si BUILD_TESTING
    add_subdirectory(apps/cli)
    add_subdirectory(apps/gui)                # find_package(Qt6) dentro; ver abajo
    if(BUILD_TESTING)
      add_subdirectory(tests)                 # solo los IT_* que cruzan varios módulos; al final
    endif()

- **Un `CMakeLists.txt` por módulo, con `PUBLIC`/`PRIVATE` explícitos.** `target_link_libraries(degoras_core PUBLIC degoras_result … PRIVATE …)`. Cada módulo publica sus cabeceras en `include/degoras/<módulo>/` (`target_include_directories(... PUBLIC include)`), de modo que `#include "degoras/core/…"` revela de qué módulo viene un tipo. Alias `degoras::<módulo>`.
- **Qt solo en `apps/gui/CMakeLists.txt`.** `find_package(Qt6 COMPONENTS Widgets REQUIRED)` va dentro; si falta Qt, `apps/gui` se puede omitir con una opción (`DEGORAS_BUILD_GUI`, por defecto `ON`) y el resto compila. Así la CLI y los tests no exigen Qt.
- **Versión de C++ y `dpot` [Propuesta, D17].** **Nuestros targets van en C++20** (`target_compile_features(... PUBLIC cxx_std_20)`, decidido en `fuente_fotogramas.md` D6) y **`libs/dpot` conserva su C++17 en su propio target**: `dpot` fija `CMAKE_CXX_STANDARD 17` en su ámbito (`set(CMAKE_CXX_STANDARD 17)` en `libs/dpot/CMakeLists.txt`) y no se toca. Por eso no se pone `CMAKE_CXX_STANDARD` global en la raíz. `DegorasOpticalTracking` es una biblioteca estática: nuestros targets C++20 la enlazan y, al incluir sus cabeceras, las compilan en C++20. **SUPUESTO:** esas cabeceras compilan en C++20 con ucrt64 y clang64 (se comprueba en la issue 16 con una unidad de traducción mínima que las incluya). El ROA lo confirmó el 13/12/2026: C++20 no es problema para integrarlo en Degoras (§11, pregunta 1).
- **Rutas.** Nada de rutas absolutas ni letras de unidad (contexto §7): el toolchain de vcpkg lo pasa quien configura (`CMAKE_TOOLCHAIN_FILE`), no el `CMakeLists.txt`.
- **Compilación con los dos toolchains** (ucrt64 y clang64, contexto §7), con CMake y Ninja; QMake prohibido.

### 9.3 Dónde van los tests **[Propuesta, D15]**

**Cada librería guarda en `libs/<módulo>/tests/` sus `UT_*` y los `IT_*` que solo prueban ese módulo (aunque usen `dpot` o datos reales), y sus datos pequeños propios en el `tests/data/` de la librería; se registran desde el `CMakeLists.txt` de la librería. En la raíz:** `tests/integration/` para los `IT_*` que cruzan varios módulos nuestros, `tests/data/` para los datos compartidos (recortes reales, series sintéticas del generador de la issue 13) y `tests/support/check.h` (expuesto como target `INTERFACE`, nombre propuesto `degoras_test_support`, que enlazan los tests de cada librería). Razones:

1. **Es lo que ya hace el código existente** (`libs/frame_source/tests`, con sus datos, y `libs/astrometry/tests`, con `UT_*` e `IT_*`): ningún test cambia de carpeta.
2. **Cada módulo se prueba junto a su código y es autosuficiente**: se puede copiar, compilar y probar suelto.
3. **Es la forma de `dpot`**, cuyos tests viven en la librería (`libs/dpot/testing/`, un ejecutable por fichero), lo que facilita al ROA leerlos y aprovecha el mismo nombrado y las etiquetas `unit`/`integration`.
4. **Los `IT_*` entre módulos y los datos compartidos, que no pertenecen a un módulo, siguen en un único sitio** (`tests/integration/`, `tests/data/`), con el soporte común (`tests/support/check.h`).

**Coste.** Las librerías llevan su carpeta `tests/` cuando el ROA las integre. Se mitiga con la opción `BUILD_TESTING` (estándar de CTest, `ON` por defecto), que permite omitirlos **[Propuesta]**.

**Qué cambia en el código existente [Propuesta].** `frame_source` ya usa `BUILD_TESTING` y solo cambiaría el `check.h` de `dpot` (`libs/dpot/testing/support/check.h`) por `degoras_test_support`; `astrometry` (PR #72) registra sus tests sin condición y los metería en `if(BUILD_TESTING)`, y define su propio `CHECK` en `UT_PlateSolver.cpp`. Ambos pasan a `degoras_test_support` cuando exista `tests/support` (en su PR o en la issue 16); ninguno bloquea nada.

**Convenciones [Propuesta, D15].**

- Un ejecutable por fichero, registrado con `add_test`; nombres `UT_<Módulo>` e `IT_<Caso>`; etiquetas `unit` e `integration` (como los `set_tests_properties` de `libs/dpot/testing/CMakeLists.txt`). Un test sin sus datos sale con código 77 y `SKIP_RETURN_CODE 77`, como los `IT_*` de `dpot`, para que `ctest` los cuente como *Skipped* y no como fallo.
- **Sin dependencias nuevas** (reglas del proyecto; el entorno es el de contexto §7): se propone un `tests/support/check.h` mínimo (`CHECK`, `CHECK_NEAR`), con la forma del de `dpot` (`libs/dpot/testing/support/check.h`), en lugar de GoogleTest o Catch2, que **no están en la lista de contexto §7**. Se pregunta al equipo (§11, pregunta 4).
- **Datos sintéticos de solución conocida** (posición real conocida → error medible) para todo lo del producto, como piden las reglas del proyecto; el generador es la issue 13.

### 9.4 Cómo se activan los tests con CTest **[Propuesta, D16]**

- **`include(CTest)` en la raíz, antes de `add_subdirectory`; define `BUILD_TESTING` y llama a `enable_testing()`.** Es lo que hace hoy `CMakeLists.txt`, adoptado en la PR #56. Los objetivos de *dashboard* que añade no molestan. Si alguna librería llama además a `enable_testing()` en su ámbito (`frame_source` lo hace), es inofensivo.
- **Los tests de `dpot` se ven desde la raíz.** Se mantiene como está: `dpot` registra los suyos y la raíz los recoge. Pasan a ser parte de `ctest` de la raíz con las etiquetas `unit` e `integration`. Los `IT_*` de `dpot` y los nuestros se saltan si faltan `databases/` o `images/` (`DPOT_DATA_DIR`, en `CMakeLists.txt`).
- **Uso:** `ctest --output-on-failure` (todos), `ctest -L unit` (rápidos, sin datos), `ctest -L integration` (con datos), `ctest -N` (lista sin ejecutar; es el primer diagnóstico si se ve «Total Tests: 0»).
- **Un test nuevo no puede ser invisible.** Se propone que `tests/CMakeLists.txt` (el último en configurarse, con los de todas las librerías ya registrados) falle al configurar si `ctest -N` no lista ninguno **[Propuesta]**: ayuda a detectar este mismo síntoma al añadir módulos.

---

## 10. Dependencias externas por módulo

Versiones de contexto §7: Qt 6.11.2, OpenCV 4.14.0 (sin FFmpeg; el ROA aceptó añadirlo con vcpkg el 13/12), spdlog 1.17.0, fmt 12.2.0, nlohmann-json, curl 8.23.0, openssl 3.6.5; SuperNOVAS 1.8.0 con el overlay del repositorio (`find_package(supernovas CONFIG REQUIRED)`). **No se añaden dependencias** (reglas del proyecto), salvo FFmpeg en OpenCV (`opencv4[ffmpeg]` con vcpkg), aceptado por el ROA el 13/12/2026.

| Módulo | Qt | OpenCV | nlohmann-json | spdlog | SuperNOVAS | Por qué |
|---|:-:|:-:|:-:|:-:|:-:|---|
| `dpot` | — | — | — | — | — | Solo `Threads`; trae su PNG (stb) y su solver (`find_package(Threads)` y `target_link_libraries` de `libs/dpot/CMakeLists.txt`) |
| `frame_source_api` | — | **Sí** (cabeceras) | — | — | — | `Frame::view()` devuelve `cv::Mat` y `Frame` está en la interfaz (`fuente_fotogramas.md` §2.2) |
| `frame_source` | — | **Sí** (heredado de la API) | — | opcional | — | Construye la vista `cv::Mat` sin copia de `Frame` (plan-issues.md issue 11); el vídeo AVI usará `cv::VideoCapture` solo cuando haya FFmpeg (contexto §7; el ROA aceptó añadirlo con vcpkg el 13/12) |
| `calibration` | — | **Sí** (heredado) | **Sí** | opcional | — | Lee el JSON de calibración (`calibracion.md` §10). Usa `CameraModel` de `dpot`, no OpenCV |
| `mount_signal` | — | **Sí** (heredado) | — | — | — | Solo estándar (OpenCV heredado) |
| `astrometry` | — | — | — | opcional | **Sí** | Az/El observados con SuperNOVAS (contexto §9); el plate solving va por `dpot` |
| `result` | — | **Sí** (heredado) | **Sí** | — | — | Serialización a JSON (contexto §5) |
| `core` | — | **Sí** | — | opcional | — | Preprocesado y medida con OpenCV y `dpot`; hereda `nlohmann-json` de `result` |
| `apps/cli` | — | — | — | opcional | — | Sin GUI; escribe CSV/JSON con `result` |
| `apps/gui` | **Sí** | — | — | opcional | — | Qt Widgets, único módulo con Qt (contexto §5) |

- **spdlog** (y fmt, que es su base) está en el entorno, pero ningún contrato lo exige. Se propone usarlo solo para el registro (avisos de `PacedSource`, `warnings` de la serie), y **no** para la comunicación entre módulos, que es por estructuras de datos **[Propuesta]**. La interfaz de registro se decide al implementar; se pregunta en §11.
- **curl y openssl** no los usa ningún módulo nuestro; vienen con el entorno (SuperNOVAS 1.7.2 dependía de curl, contexto §7).
- **ZeroMQ** no está en el entorno y solo se añadiría «si da tiempo» (contexto §5); queda fuera de esta arquitectura.

---

## 11. Preguntas abiertas

### Para el ROA (Discord)

1. **Estándar de C++.** Nuestros targets van en C++20 (`fuente_fotogramas.md` D6) y `libs/dpot` sigue en C++17 en su propio target. ¿Necesitáis que nuestro código sea C++17 para integrarlo en Degoras? **Respondida (ROA, 13/12/2026): C++20 no es problema; ellos pasarán a C++20 más adelante.**
2. **DegorasZwoASI.** ¿Entrega fotogramas por *callback*, por bloqueo (`read` con espera) o con una cola propia? Condiciona dónde vive el hilo de captura (§6.1; `fuente_fotogramas.md` §6.3). **Respondida (ROA, 13/12/2026):** DegorasZwoASI admite lecturas bloqueantes en bucle o callback; elegimos nosotros. **[Propuesta]** lectura bloqueante dentro de la implementación de `FrameSource` (encaja con *pull*, sin cola extra); el callback con cola acotada queda como alternativa.

La señal de montura ya no se pregunta. Requisito (ROA, 05/12): la definición la proponemos nosotros y los cortes del enlace serán de microsegundos (`estados.md` §6.2 y §15). Lo que de ella necesita esta arquitectura, el retraso respecto a la imagen y desde qué hilo se lee (§6.1), lo fija `senales_externas.md` (issue 5, aprobado).

### Para el equipo

3. **Dónde van los tests.** **Resuelta [Propuesta]:** tests por librería (`libs/<módulo>/tests/`) y en la raíz solo lo común (§9.3). Javi (16/12) y Dani (17/12, en la PR #34) de acuerdo.
4. **Marco de pruebas.** ¿Un `check.h` propio como el de `dpot` o se pide GoogleTest/Catch2 al ROA para el entorno? No se añade nada sin preguntar.
5. **Tipos de estado en `result`.** ¿Conforme con que `libs/result` declare los tipos de `estados.md` §11 en el espacio `tracking` (D7)? Dani (issue 2) fija ahí la forma exacta de los campos. **Respondida:** Dani (issue 2) de acuerdo; Juan (issue 4) confirma el 13/12/2026 que el contrato de estados no cambia: `estados.md` define los tipos en el espacio `tracking`, pero no fija en qué target se declaran. Se añade `tracking::LaserFiringStatus` junto a `MountSignalStatus` (tipo aprobado en `contrato_salida.md`; valores **[Propuesta]**, `senales_externas.md` §4).
6. **Licencias del resto de dependencias.** Quién revisa las de OpenCV, Qt, nlohmann-json, spdlog y SuperNOVAS y dónde se anotan. Solo afectan a la distribución de binarios (no al desarrollo), así que es del equipo, no del ROA. Incluye el aviso de atribución del catálogo IAU-CSN en la GUI.
7. **`core::Session` en `core` o en `apps`.** Se propone en `core` para que la GUI y la CLI compartan el bucle (D8); la alternativa es que cada aplicación escriba el suyo, con riesgo de que diverjan.
8. **Lectura anticipada en `PngSequenceSource` (D18).** Mejora futura, **no implementada**: el `PngSequenceSource` actual (PR #56) lee de forma síncrona, que equivale a `read_ahead` = 0. ¿Se aborda y con qué valor por defecto? Solo si la medida de §6.5 lo justifica, en una issue nueva. Si se hace, ¿basta una posición de cola (~52 MB para el RASA)?
9. **Registro.** ¿spdlog o solo `warnings` en las estructuras? (§10).
10. **«Total Tests: 0».** ¿Quién puede enviar el directorio de compilación y la orden exacta con que lo ve? (§9.1).
11. **Presets de CMake en la raíz.** `dpot` trae `CMakePresets.json` solo en `libs/dpot/`. La issue 16 (`docs/plan-issues.md`) ya prevé un `CMakePresets.json` en la raíz (ucrt64 y clang64, Debug y Release); aquí solo se confirma que no llevará rutas absolutas ni letras de unidad.

---

## 12. Decisiones tomadas y alternativas descartadas

| # | Decisión | Alternativas descartadas o abiertas | Etiqueta |
|---|---|---|---|
| D1 | Un target CMake por módulo, `degoras_<módulo>` con alias `degoras::<módulo>`; cabeceras en `include/degoras/<módulo>/` (§2, §9.2). | *Una sola biblioteca grande*: se pierde la regla «Qt solo en `gui`» y las pruebas por módulo. | [Propuesta] |
| D2 | `frame_source` en dos targets: interfaz (`degoras_frame_source_api`) e implementaciones (`degoras_frame_source`); `core` solo depende de la interfaz (§2, §3). | *Un solo target*: `core` podría incluir `PngSequenceSource` sin darse cuenta. | [Propuesta] |
| D3 | Dependencias solo hacia abajo (§3), comprobadas con un test `UT_ArchitectureRules` por análisis de `#include`, como `UT_LayerRules` de `dpot`. | *Solo revisión humana*: se desincroniza. | [Propuesta] |
| D4 | Qt solo en `apps/gui` (contexto §5 y §8); `find_package(Qt6)` solo en su `CMakeLists.txt`. | — | Requisito (contexto §5 y §8); opción `DEGORAS_BUILD_GUI` [Propuesta] |
| D5 | `dpot` se usa sin modificar, solo desde `frame_source`, `calibration`, `astrometry` y `core`; faster-astap solo a través de `solve/solver.h`, nunca enlazado por nosotros (§2). | *Enlazar faster-astap directamente*: rompe la costura que el ROA preparó para DegorasAstrometry (`libs/dpot/docs/02_arquitectura.md` §2). | [Propuesta]; «sin modificar» es requisito (contexto §4) |
| D6 | SuperNOVAS solo en `astrometry` (§2, §10). | *Usarlo también en `calibration`*: la elevación sale de `calibracion.md` §8.1 y no lo necesita. | [Propuesta]; que se use SuperNOVAS en vez de `horizon.h` es requisito (contexto §9) |
| D7 | Los tipos de datos de `estados.md` §11 (`TrackState`, `LostCause`, `Counters`, `Transition`, `StepInput`, `StepResult`…) y `LaserFiringStatus` (tipo aprobado en `contrato_salida.md`; valores **[Propuesta]**, `senales_externas.md` §4), junto a `MountSignalStatus`, se declaran en el target `result` **conservando el espacio de nombres `tracking`**; la lógica (`TrackingMachine`, `Params`) queda en `core` (§2). El contrato de estados no cambia. | *Tipos en `core`*: `result` dependería de `core` o habría un ciclo. *Mover los tipos a otro espacio de nombres*: obligaría a cambiar `estados.md`. | [Decidido] (pregunta 5; Dani y Juan de acuerdo, 13/12/2026) |
| D8 | `core::Pipeline` es un paso síncrono sin hilos; `core::Session` es el bucle con hilo, que comparten GUI y CLI; `astrometry` entra por la interfaz `PlateSolver` (§4, §6). | *Bucle en cada aplicación*: puede divergir. | [Propuesta] (pregunta 7). La máquina pura es [Decidido, D17 de `estados.md`] |
| D9 | **Dos hilos de la aplicación en esta fase**: el de procesado, que llama a `read()`, y el de la GUI. Cualquier hilo de lectura o captura va dentro de la fuente (DegorasZwoASI; la lectura anticipada de PNG, D18, es una mejora futura). Plate solving: se ejecuta en el hilo de procesado, pero no en cada fotograma: solo al buscar la placa o al perderla. Es una consecuencia del requisito de ~100 ms por fotograma con 4–5 s de arranque aceptables (contexto §5), no un requisito en sí. Se mantiene así hasta que una medida diga lo contrario. | *A: hilo de lectura separado fuera de la fuente, con cola*: cambia el contrato y rompe la contrapresión de `Fast`. *B: hilo de astrometría ya desde el principio*: sin medida que lo justifique. | Solo *pull* [Decidido, `fuente_fotogramas.md` §4]; adaptador de cámara con cola [Decidido, §6.3; capacidad de la cola, §5]; [Propuesta] el plate solving en el hilo de procesado y el resto |
| D10 | `core` entrega un `FrameOutput` (fotograma y `FrameResult`) a un `ResultSink`, una **interfaz** con `push` que implementan las aplicaciones (§6.2); `core` ofrece además un `CallbackSink` que envuelve una función. La GUI lo adapta a una ranura *latest-wins* con `mutex` y a una señal Qt en cola. | *`core` con señales Qt*: rompe «Qt solo en `gui`». *Cola ilimitada*: crece sin tope. *Una `std::function`*: no deja que cada sumidero tenga su propio estado (último gana, «guardarlo todo», CLI). | [Propuesta]. *Latest-wins*, máximo 2 fotogramas [Decidido, `fuente_fotogramas.md` §5] |
| D11 | Parada: `request_stop()` + `atomic` + `join()`, sin `detach`; resultado final con `session = Finished` (§6.3). | *`detach`*: el hilo podría usar una fuente destruida. | `request_stop()` de la fuente [Decidido, `fuente_fotogramas.md` §4]; secuencia [Propuesta] |
| D12 | Nada lanza hacia fuera; el fallo es un estado en el resultado; barrera `try/catch` en la frontera de cada módulo y en el hilo de procesado; `astrometry` con `AstroStatus` y `mount_signal` con `MountSignalStatus` (§7). | *Excepciones*: prohibidas por la pérdida de blanco sin cierres (contexto §5). | Sin excepciones [Decidido, `fuente_fotogramas.md` D6]; aplicación a `astrometry`, `mount_signal` y la barrera [Propuesta] |
| D13 | Un `TargetDetector` por modo y un `BeamDetector` secundario, sobre una sola máquina; el modo se elige al empezar la sesión (§5). | *Tres aplicaciones*: duplica el flujo común de la tabla de §5.1 (aunque la propuesta de Ángel, contexto §5, ya es una sola aplicación). | Una máquina, modos excluyentes y haz secundario [Decidido, `estados.md` D13]; la selección y la forma de las estrategias [Propuesta] |
| D14 | Licencias: repositorio GPL-3.0-or-later; faster-astap en MPL-2.0 por fichero (§8). Además, sin mezclar código nuestro en ficheros de faster-astap, y IAU-CSN con atribución. | — | Repositorio y faster-astap: Requisito (ROA, 18/11; contexto §5 y §12). No mezclar código y la atribución IAU-CSN: [Propuesta]. Compatibilidad GPL/MPL y obligaciones al distribuir: SUPUESTO |
| D15 | Los `UT_*` y los `IT_*` de un módulo, con sus datos propios, en la librería (`libs/<módulo>/tests/`); en la raíz solo los `IT_*` entre varios módulos (`tests/integration/`), los datos compartidos (`tests/data/`) y `tests/support/check.h` (target `degoras_test_support`); `check.h` propio (§9.3). Opción `BUILD_TESTING` (de CTest). | *`tests/<módulo>/` en la raíz* (versión anterior): obligaba a mover los tests que ya existen en frame_source y astrometry y separaba cada test de su código. *GoogleTest/Catch2*: dependencia nueva. | [Propuesta] (pregunta 3: Javi y Dani de acuerdo; pregunta 4 abierta) |
| D16 | `include(CTest)` en la raíz y antes de `add_subdirectory` (adoptado en la PR #56); `BUILD_TESTING` controla nuestros tests; los de `dpot` se recogen desde la raíz (§9.4). | *`enable_testing()` sin CTest más una opción propia `DEGORAS_BUILD_TESTING`* (versión anterior): una opción más sin ventaja y obligaba a cambiar `frame_source`. | [Propuesta]; el estado actual lo cumple (PR #56) |
| D17 | Nuestros targets en C++20 (`target_compile_features(... PUBLIC cxx_std_20)`, por target y sin `CMAKE_CXX_STANDARD` global); `libs/dpot` mantiene su C++17 en su propio target (§9.2). | *C++17 para todo*: ya descartado en el contrato de la fuente. *`CMAKE_CXX_STANDARD 20` global*: lo heredaría el entorno de `dpot` sin necesidad. | C++20 [Decidido, `fuente_fotogramas.md` D6; confirmado por el ROA el 13/12]; el reparto por target [Propuesta]; compatibilidad de las cabeceras de `dpot` en C++20 SUPUESTO (se comprueba en la issue 16) |
| D18 | **Lectura anticipada, mejora futura y no implementada:** el `PngSequenceSource` actual (PR #56) lee de forma síncrona, que equivale a `read_ahead` = 0. Si la medida lo justifica, se abordará en una issue nueva en un hilo interno de `PngSequenceSource`, con cola acotada (`read_ahead`, 0 = desactivada), sin cambiar la interfaz (§6.5). Se mide `read_ms` y `process_ms` por fotograma, en `Fast` y `Realtime`, con y sin ella, y se anota en `docs/experimentos/`. | *No hacer nada*: lectura y procesado se suman (~100 ms + procesado) y en `Realtime` baja la cadencia. *Hilo de lectura fuera de la fuente* (D9, A). | [Propuesta]; que un hilo de captura viva dentro de la fuente en vivo es [Decidido, `fuente_fotogramas.md` §6.3]. **Nota [Decidido, 26/12/2026]:** la lectura anticipada para la cadencia real del simulador va en un decorador con réplicas (`ReadAheadSource`), no en un hilo interno de `PngSequenceSource`, porque con un hilo la RASA no llega a su periodo (≈ 310 ms de lectura frente a 285 ms; `docs/experimentos/2026-12-26_lectura_png_tamano_real.md`). Ver `docs/diseno/simulador.md` §4.3 |
