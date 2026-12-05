# Contrato de salida (`result` y serialización JSON)




**Estado:** borrador para revisión (2026-12-04)  
**Autor del diseño:** Daniel  
**Revisores:** Juan y Jose  
**Issue:** #15 «Contrato de salida (resultado y JSON)» (`docs/plan-issues.md`), milestone *Fase 1 - Contratos*.  
**Requisitos que cubre:** `docs/contexto_proyecto.md` §5 (salida como estructura C++ serializable a JSON con `nlohmann-json`, campos mínimos, pérdida de blanco con último valor congelado) y §8.7 (`result`).  
**Depende de:**
- `docs/diseno/fuente_fotogramas.md` (issue #14): índice, hora y calidad temporal del fotograma (`FrameTime`), cámara (`camera_id`) y fotogramas descartados (`SourceStats::dropped`).
- `docs/diseno/calibracion.md` (issue #16): estado de calibración (`BoundCalibration`), desvío en cielo (`SkyOffset`, `DazReason`) y formato de la referencia usada (§4.3).

## Cómo leer este documento

Cada decisión lleva una etiqueta siguiendo el criterio del repositorio:

- **[Decidido]**: Heredado como requisito confirmado del ROA, del contexto del proyecto o decidido en los contratos previos (`fuente_fotogramas.md`, `calibracion.md`, `tracking.md`).
- **[Propuesta]**: Diseño propuesto en este contrato para cubrir los puntos delegados a la salida, pendiente de revisión por el equipo.
- **SUPUESTO**: Parámetro o detalle pendiente de confirmar con el ROA o validar con datos reales.

Todo el pseudocódigo es C++20 sin implementación y no se ha compilado. Los nombres de campos JSON van en `snake_case` con la unidad explícita en el nombre (`_px`, `_arcsec`, `_s`), siguiendo la convención de `calibracion.md`.




## 1. Propósito y responsabilidades

El módulo `result` actúa como la **capa de agregación y serialización** al final del procesamiento de cada fotograma. Recoge las salidas de los módulos anteriores (`tracking`, `calibration` y `frame_source`) y las empaqueta en una única estructura C++ (`FrameResult`) serializable a JSON mediante `nlohmann-json`.

**Responsabilidades**
1. Consolidar en una estructura única por fotograma el desvío (en píxeles y arcsec), el estado del seguimiento, el punto de referencia usado y los metadatos temporales.

2. Garantizar que la salida sea **autocontenida**: ni la interfaz gráfica ni el sistema del ROA tienen que adivinar respecto a qué referencia se mide, qué cámara se usó o si el vector es reciente o congelado (`calibracion.md` §4.3).

3. Serializar `FrameResult` a JSON válido **sin lanzar excepciones** y asegurando que ningún valor no finito (`NaN` o infinito) llegue al JSON (`calibracion.md` §13).

4. Evaluar y publicar el aviso geométrico de aproximación plana («lejos del centro», delegado explícitamente por `calibracion.md` §8.4).

**Fuera de `result`**
- Detectar centroides, medir anchura (FWHM), detectar saturación o localizar el haz láser.

- Convertir píxeles a arcsec, resolver puntos de referencia o calcular cotas de incertidumbre (pertenece a `calibration`).

- Decidir transiciones de estado (`Searching`, `Tracking`, `Unstable`, `Lost`) o congelar vectores antiguos (pertenece a `tracking`).

- El envío por red al sistema del ROA o el pintado en pantalla con Qt (`apps/gui`).




## 2. Estructura de salida en C++ (`FrameResult`) **[Propuesta]**

Reutiliza directamente los tipos definidos en `frame_source`, `calibration` y `tracking` para evitar conversiones redundantes.

```cpp
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Cabeceras de los contratos previos de los que depende este módulo
// #include "frame_source.hpp"
// #include "calibration.hpp"
// #include "tracking.hpp"

namespace result {

// Detección secundaria del haz láser (o principal si estamos en modo Beam)
struct LaserBeamOutput {
    bool detected = false;                  // true si se ve el láser en esta foto o false en caso contrario
    std::optional<double> centroid_x_px;    // Coordenadas (X,Y) en píxeles de dónde está el láser (vacío si detected == false)
    std::optional<double> centroid_y_px;
};

// Detección puntual de una estrella de campo (para pintar en pantalla o en modo estrellas)
struct StarDetection {
    double x_px;                            // Posición (X,Y) de cada estrella en píxeles del fotograma
    double y_px;
    std::optional<double> fwhm_px;          // Anchura/grosor de la estrella en píxeles (opcional, puede no calcularse)
};

// Métricas sobre el brillo y nitidez del objetivo que estamos siguiendo (ampliable según §5 del contexto)
struct TargetMetrics {
    std::optional<double> fwhm_px;          // Anchura de la mancha de luz del objetivo en píxeles (mide si está borroso)
    std::optional<double> fwhm_arcsec;      // Esa misma anchura pasada a arcosegundos (vacío si no hay calibración)
    std::optional<double> peak_adu;         // Brillo máximo alcanzado por el píxel más brillante del objetivo
    bool saturated = false;                 // true si el brillo ha llegado al tope del sensor (white_level) y se ha quemado
};

// Bloque con toda la información del punto de referencia usado en esta foto (pedido en calibracion.md §4.3)
struct ReferenceOutput {
    std::string name;                       // Nombre de la referencia: "sensor_center", "field_stop", "receiver_axis", "frame_center" o "manual"
    calibration::ParamStatus status;        // Fiabilidad del dato: Confirmed, Measured, Assumed, Pending o Unknown
    calibration::ReferenceOrigin origin;    // De dónde salió: Json, Session, Manual o Derived
    double x_px;                            // Coordenadas (X,Y) de la referencia en píxeles de este fotograma (ya recortado y reducido)
    double y_px;
    std::optional<double> radius_px;        // Radio del círculo en píxeles (solo tiene sentido cuando la referencia es el diafragma "field_stop")
};

// Vector de desvío listo para enviar/guardar (junta el estado del seguimiento con los ángulos calculados)
struct VectorOutput {
    // Desvío en píxeles (convención: posición del objeto - posición de la referencia)
    double dx_px;                           // Diferencia horizontal en píxeles
    double dy_px;                           // Diferencia vertical en píxeles

    // Posición exacta donde se detectó el objetivo en esta foto (en píxeles del fotograma)
    double centroid_x_px;
    double centroid_y_px;

    // Desvío en ángulos reales del cielo (vacíos si no hay calibración válida o hay desajuste de cámara)
    std::optional<double> dAzCosEl_arcsec;  // Desvío horizontal proyectado en el cielo (dAz * cos(El))
    std::optional<double> dEl_arcsec;       // Desvío vertical en elevación (dEl)
    std::optional<double> dAz_arcsec;       // Giro real del eje acimutal del telescopio (dAzCosEl / cos(El)); vacío si no se puede calcular
    calibration::DazReason daz_reason;      // Explica por qué falta dAz_arcsec (None, ElevationUnavailable, NearZenith o CalibrationWithheld)

    // Si el dato es nuevo de esta foto o es el último valor bueno congelado (viene de tracking.md)
    tracking::Freshness freshness;          // Fresh (recién medido en esta foto) o Held (valor congelado de una foto anterior)
    std::uint64_t source_frame_index;       // Número de la foto en la que se midió realmente este vector
    std::uint64_t age_frames;               // Cuántas fotos han pasado desde que se congeló (0 si es Fresh)
    std::optional<double> age_s;            // Cuántos segundos han pasado desde que se congeló (vacío si no hay hora)
    bool stale;                             // true si lleva demasiado tiempo congelado y ya no es fiable

    // Aviso geométrico pedido en calibracion.md §8.4
    bool far_from_center = false;           // true si el objeto está muy lejos del centro y la fórmula plana pierde precisión
};

// Caja principal que agrupa todo el resultado de analizar UN fotograma
struct FrameResult {

    // 1. Identificación y hora del fotograma (viene de #14 frame_source)
    std::string camera_id;                      // Cámara que hizo la foto ("ASI2600MM" o "ASI585MC")
    tracking::Mode mode;                        // Modo de trabajo activo: Stars (estrellas), Satellite (satélite) o Beam (haz)
    std::uint64_t frame_index;                  // Número secuencial de la foto (0, 1, 2...)
    std::optional<std::string> timestamp_utc;   // Hora UTC de la foto en texto ISO-8601 (vacío si no se conoce la hora)
    frame_source::TimeQuality time_quality;     // Fiabilidad de esa hora: "Measured", "Estimated" o "Unknown" (fuente_fotogramas.md §2.1)

    // 2. Estado de la sesión, de la imagen y del seguimiento (viene de tracking.md)
    tracking::SessionState session_state;       // Estado general: Running (en marcha), Finished (terminada) o Failed (fallo grave)
    tracking::InputStatus input_status;         // Estado de la foto leída: Ok, NoImage (foto corrupta/hueco), Finished o Failed
    tracking::TrackState track_state;           // Estado del seguimiento: Searching (buscando), Tracking (siguiendo), Unstable (inestable) o Lost (perdido)
    std::uint8_t unstable_causes_mask;          // Código numérico interno con las causas de inestabilidad
    std::vector<std::string> unstable_causes;   // Lista de textos legibles con el motivo de inestabilidad (ej. "MountSignal", "Blur")
    tracking::LostCause lost_cause;             // Motivo por el que se perdió el objetivo (None, TargetNotFound, NoImage, UnstableTimeout)
    tracking::MountSignalStatus mount_signal;   // Estado de la señal de la montura (NotConfigured, Inactive, Active, LinkLost)

    // 3. Contadores de diagnóstico
    std::uint64_t dropped_frames = 0;           // Total de fotos saltadas por ir en tiempo real (viene de SourceStats::dropped en #14)

    // 4. Estado de la calibración y punto de referencia usado (viene de #16 calibracion.md)
    calibration::CalibrationState calibration_state;    // Ready, Missing, Mismatch, MismatchAccepted o ReferenceUnusable
    bool calibration_provisional = true;                // true mientras el ROA no dé la calibración definitiva del nuevo sistema óptico
    ReferenceOutput reference;                          // La caja de arriba con el nombre y coordenadas del punto de referencia usado

    // 5. Vector de desvío principal (vacío mientras estamos en Searching y aún no se ha visto nada)
    std::optional<VectorOutput> vector;

    // 6. Campos opcionales / ampliables
    std::optional<TargetMetrics> target_metrics;    // Métricas de brillo y nitidez del objetivo (si se han calculado)
    LaserBeamOutput laser_beam;                     // Datos del haz láser verde (detected = false si no aparece)
    std::vector<StarDetection> stars;               // Lista de estrellas detectadas (se rellena en modo Stars)

    // 7. Diagnóstico y avisos para el operador (nunca se oculta un problema en silencio)
    tracking::JumpCheck jump_check;             // Comprobación de si el objetivo ha dado un salto brusco irreal entre fotos
    std::vector<std::string> warnings;          // Lista de avisos acumulados en este fotograma (sin .txt, referencia fuera de recorte, etc.)
};

} // namespace result

```




## 3. Reglas de serialización JSON (`nlohmann-json`) **[Propuesta]**

- **Convención de nombres:** Todas las claves JSON usan `snake_case` con la unidad explícita (`_px`, `_arcsec`, `_s`).

- **Enumerados (`enum class`):** Se serializan como cadenas de texto legibles iguales a su identificador en C++ (por ejemplo, `TimeQuality::Measured` → `"Measured"`, `TrackState::Tracking` → `"Tracking"`, `Freshness::Held` → `"Held"`).

- **Campos opcionales (`std::optional`):** Cuando no tienen valor (`std::nullopt`), se serializan explícitamente como `null` para mantener un esquema fijo y predecible tanto para la GUI como para el ROA.

- **Robustez y valores no finitos (`calibracion.md` §13):** La serialización nunca lanza excepciones. Antes de escribir un número en coma flotante en el objeto JSON, se comprueba con `std::isfinite`: cualquier `NaN` o infinito se sustituye por `null` y se registra un aviso en `warnings`.

- **Aviso «lejos del centro» (`calibracion.md` §8.4) [SUPUESTO]:** Si `|d| > far_from_center_threshold_arcsec` (valor inicial propuesto: `120.0` arcsec, equivalente a 2 arcmin), se marca `vector.far_from_center = true` y se añade un aviso en `warnings`.




## 4. Casos límite y comportamiento esperado **[Propuesta]**

| Situación | `input_status` | `track_state` | `vector` | Comportamiento detallado |
| :--- | :--- | :--- | :--- | :--- |
| **Búsqueda inicial** (aún sin detección) | `"Ok"` | `"Searching"` | `null` | No existe ningún vector previo que congelar. |
| **Seguimiento normal con calibración lista** | `"Ok"` | `"Tracking"` | Presente (`"Fresh"`) | `age_frames = 0`, `stale = false`, ángulos en arcsec rellenos. |
| **Elevación desconocida** (`dAz` no calculable) | `"Ok"` | `"Tracking"` | Presente | `dAzCosEl_arcsec` y `dEl_arcsec` presentes; `dAz_arcsec: null` y `daz_reason: "ElevationUnavailable"`. |
| **Cerca del cénit** (`cos(El) ≈ 0`) | `"Ok"` | `"Tracking"` | Presente | `dAzCosEl_arcsec` y `dEl_arcsec` presentes; `dAz_arcsec: null` y `daz_reason: "NearZenith"`. |
| **Calibración ausente o desajustada** | `"Ok"` | `"Tracking"` | Presente | Desvío en píxeles (`dx_px`, `dy_px`) relleno; ángulos en arcsec a `null` y `daz_reason: "CalibrationWithheld"`. |
| **Pérdida temporal o maniobra de montura** | `"Ok"` | `"Unstable"` o `"Lost"` | Presente (`"Held"`) | Mantiene el último vector válido congelado incrementando `age_frames` y `age_s` hasta superar el límite (`stale: true`). |
| **Fotograma ilegible / corrupto** | `"NoImage"` | `"Searching"`, `"Unstable"` o `"Lost"` | `"Held"` (si había vector previo) o `null` (si estaba en `"Searching"`) | Mantiene congelado (`"Held"`) el último vector válido en sesión (y `null` únicamente si ocurre en `Searching` sin detección previa); `target_metrics: null`, `laser_beam.detected: false`, `stars: []` y aviso registrado en `warnings`. |

### Ejemplo de salida JSON (seguimiento nominal con calibración activa)

```json
{
  "camera_id": "ASI2600MM",
  "mode": "Satellite",
  "frame_index": 42,
  "timestamp_utc": "2026-12-04T18:30:12.450Z",
  "time_quality": "Measured",
  "session_state": "Running",
  "input_status": "Ok",
  "track_state": "Tracking",
  "unstable_causes_mask": 0,
  "unstable_causes": [],
  "lost_cause": "None",
  "mount_signal": "Inactive",
  "dropped_frames": 0,
  "calibration_state": "Ready",
  "calibration_provisional": true,
  "reference": {
    "name": "sensor_center",
    "status": "Confirmed",
    "origin": "Json",
    "x_px": 1562.0,
    "y_px": 1044.0,
    "radius_px": null
  },
  "vector": {
    "dx_px": -12.4,
    "dy_px": 8.1,
    "centroid_x_px": 1549.6,
    "centroid_y_px": 1052.1,
    "dAzCosEl_arcsec": -4.65,
    "dEl_arcsec": 3.04,
    "dAz_arcsec": -6.58,
    "daz_reason": "None",
    "freshness": "Fresh",
    "source_frame_index": 42,
    "age_frames": 0,
    "age_s": 0.0,
    "stale": false,
    "far_from_center": false
  },
  "target_metrics": {
    "fwhm_px": 4.2,
    "fwhm_arcsec": 1.58,
    "peak_adu": 41200.0,
    "saturated": false
  },
  "laser_beam": {
    "detected": false,
    "centroid_x_px": null,
    "centroid_y_px": null
  },
  "stars": [],
  "jump_check": {
    "checked": true,
    "rejected": false
  },
  "warnings": []
}
```
#### Cómo leer este ejemplo JSON (bloque a bloque)

Este ejemplo muestra un fotograma (n.º 42) en modo seguimiento de satélite, con calibración válida y objetivo detectado sin incidencias:

- **Identificación y tiempo (`camera_id` … `time_quality`):** La imagen proviene de la cámara `ASI2600MM` en modo `Satellite`, corresponde al fotograma `42` y tiene marca temporal UTC medida directamente por la cámara/driver (`"Measured"`).

- **Estado del seguimiento y sesión (`session_state` … `dropped_frames`):** La sesión está activa (`"Running"`), la imagen se leyó bien (`"Ok"`) y el objetivo se está siguiendo con normalidad (`"Tracking"`). No hay causas de inestabilidad ni de pérdida activas, la señal externa de la montura está inactiva (`"Inactive"`) y no se ha descartado ningún fotograma (`0`).

- **Calibración y referencia (`calibration_state`, `calibration_provisional`, `reference`):** La calibración está operativa (`"Ready"`), aunque marcada como provisional (`true`) a la espera de los parámetros definitivos del ROA. El desvío se mide respecto al centro del sensor (`"sensor_center"`), dato confirmado (`"Confirmed"`) cargado desde JSON en el píxel `(1562.0, 1044.0)`. Como no es un diafragma circular, `radius_px` viaja como `null`.

- **Vector de desvío (`vector`):** El centroide se detectó en `(1549.6, 1052.1)`, lo que supone un desvío de `-12.4` px en horizontal y `+8.1` px en vertical (`objeto - referencia`). En cielo equivale a `-4.65` arcsec en `dAz·cos El`, `3.04` arcsec en `dEl` y `-6.58` arcsec en `dAz` de encoder (`daz_reason: "None"` porque la elevación es válida y no está cerca del cénit). Al ser `"Fresh"` con `age_frames: 0`, el dato es recién medido en este mismo fotograma y no está congelado ni lejos del centro (`far_from_center: false`).

- **Métricas ampliables (`target_metrics`, `laser_beam`, `stars`):** El objetivo presenta una anchura (FWHM) de `4.2` px (`1.58` arcsec) y un brillo pico de `41200.0` ADU sin saturar (`saturated: false`). No se ha detectado haz láser secundario (`detected: false`, coordenadas a `null`) y la lista `stars` está vacía por encontrarse en modo `Satellite`.

- **Diagnóstico y avisos (`jump_check`, `warnings`):** El filtro de saltos bruscos validó la detección (`checked: true`, `rejected: false`) y no hay avisos activos para el operador (`[]`).



## 5. Preguntas abiertas para el ROA

1. **Consumo del JSON por el bucle del ROA:** ¿Tienen preferencia por algún nombre de clave concreto o estructura plana/anidada para leer `dAzCosEl_arcsec`, `dEl_arcsec` y `dAz_arcsec` en su sistema de guiado?

2. **Representación de valores ausentes:** ¿Prefieren que los campos no disponibles (como `dAz_arcsec` sin elevación o `vector` en búsqueda) viajen explícitamente como `null` (esquema fijo) o que se omita la clave del objeto JSON?

3. **Umbral de aproximación plana (`far_from_center`):** ¿A partir de cuántos arcosegundos o arcminutos consideran que el desvío pierde precisión lineal y debe activarse el aviso para el operador?