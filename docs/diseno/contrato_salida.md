# Contrato de salida (`result` y serialización JSON)




**Estado:** aprobado (PR #32 del oficial, fusionada el 08/12/2026)  
**Autor del diseño:** Daniel  
**Revisores:** Juan y Jose  
**Issue:** «Contrato de salida (resultado y JSON)» (issue 2 de `docs/plan-issues.md`; #15 en GitHub), milestone *Fase 1 - Contratos*.  

**Requisitos que cubre:** `docs/contexto_proyecto.md` §5 (salida como estructura C++ serializable a JSON con `nlohmann-json`, campos mínimos, pérdida de blanco con último valor congelado), §8.7 (`result`) y requisitos del ROA del 05/12/2026.  

**Depende de:**
- `docs/diseno/fuente_fotogramas.md` (issue 1 de `docs/plan-issues.md`; #14 en GitHub): índice, hora y calidad temporal del fotograma (`FrameTime`) y cámara (`camera_id`).

- `docs/diseno/calibracion.md` (issue 3 de `docs/plan-issues.md`; #16 en GitHub): estado de calibración (`BoundCalibration`), desvío completo (`calibration::Deviation`, `SkyOffset`, `DazReason`) y formato de la referencia usada y pedida (§4.3 y §11).

- `docs/diseno/estados.md` (issue 4 de `docs/plan-issues.md`; #17 en GitHub): estados del seguimiento (`TrackState`), sesión (`SessionState`), entrada (`InputStatus`), señal de montura (`MountSignalStatus`, `mount_link_lost`), criterio de salto (`JumpCheck`), contadores (`Counters`, incluido `dropped`) y transiciones (`Transition`).


**Revisión del 2026-12-16 (requisitos del ROA, 16/12/2026).** El ROA indica que la punta del cono del haz marca la posición del láser y que la corrección la lleva al punto de apuntado, que es la posición del objeto más un offset configurable en Az/El (por defecto 0, 0 = sobre el objeto) (`docs/contexto_proyecto.md` §5). `LaserBeamOutput` pasa de un centroide a la punta del cono, y añade el punto de apuntado, el offset usado y la corrección (§2, §3 y §4). Propone Juan; revisa Daniel. Los nombres y la forma son **[Propuesta]**, pendientes de revisión; lo que dice el ROA es **Requisito (ROA, 16/12/2026)**. No cambia nada más del contrato.




## Cómo leer este documento

Cada decisión lleva una etiqueta según `docs/diseno/README.md` («Etiquetas de decisión»):

- **[Decidido]**: Decidido de forma explícita en el diseño del proyecto o en los contratos previos; cuando viene de otro contrato, se cita dónde («[Decidido] en `contrato_x.md` §X»).

- **[Propuesta]**: Diseño propuesto en este contrato para cubrir los puntos delegados a la salida, pendiente de revisión por el equipo.

- **SUPUESTO**: Parámetro o detalle pendiente de confirmar con el ROA o validar con datos reales.

- **Requisito (ROA, fecha)**: Pedido o confirmado directamente por el ROA; se respeta y no se discute aquí.

Todo el pseudocódigo es C++20 sin implementación y no se ha compilado. Los nombres de campos JSON van en `snake_case` con la unidad explícita en el nombre (`_px`, `_arcsec`, `_s`), siguiendo la convención de `calibracion.md`.

---




## 1. Propósito y responsabilidades

El módulo `result` actúa como la **capa de agregación y serialización** al final del procesamiento de cada fotograma. Recoge las salidas de los módulos anteriores (`estados`, `calibration` y `frame_source`) y las empaqueta en una única estructura C++ (`FrameResult`) serializable a JSON mediante `nlohmann-json`.

**Responsabilidades**
1. Consolidar en una estructura única por fotograma el desvío (en píxeles y arcsec), el estado del seguimiento, los contadores/transiciones de diagnóstico, el punto de referencia usado (y pedido, si aplica) y los metadatos temporales.

2. Garantizar que la salida sea **autocontenida**: ni la interfaz gráfica ni el sistema del ROA tienen que adivinar respecto a qué referencia se mide, qué cámara se usó, si los arcosegundos son fiables (`MismatchAccepted`) o si el vector es reciente o congelado (`calibracion.md` §4.3).

3. Serializar `FrameResult` a JSON válido **sin lanzar excepciones** y asegurando que ningún valor no finito (`NaN` o infinito) llegue al JSON (**[Decidido]** en `calibracion.md` §13).

4. Evaluar y publicar el aviso geométrico de aproximación plana («lejos del centro», delegado explícitamente por `calibracion.md` §8.4).

**Fuera de `result`**

- Detectar centroides, medir anchura (FWHM), detectar saturación o localizar el haz láser.

- Convertir píxeles a arcsec, resolver puntos de referencia o calcular cotas de incertidumbre (pertenece a `calibration`).

- Decidir transiciones de estado (`Searching`, `Tracking`, `Unstable`, `Lost`) o congelar vectores antiguos (pertenece a la máquina de estados, `estados.md`).

- El envío por red al sistema del ROA o el pintado en pantalla con Qt (`apps/gui`).

---




## 2. Estructura de salida en C++ (`FrameResult`) **[Propuesta]**

Reutiliza directamente los tipos definidos en `frame_source`, `calibration` y `tracking` (`estados.md` §11, declarados en el target `result` según `arquitectura.md` D7) para evitar conversiones redundantes.

```cpp
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Cabeceras de los contratos previos y tipos declarados en el target result (arquitectura.md D7)
// #include "degoras/frame_source/..."
// #include "degoras/calibration/..."
// #include "degoras/result/tracking_types.hpp"     // namespace tracking (los tipos de tracking se declaran en result; no hay estados.hpp)

namespace result {

// Offset de apuntado del haz, en unidades del cielo (como el desvío de la salida). Parámetro de la sesión, no de la calibración
struct AimOffsetOutput {
    double daz_cos_el = 0.0;                // arcsec
    double del = 0.0;                       // arcsec
};

// Motivo de ausencia de la corrección del haz (mismo estilo que calibration::DazReason)
enum class CorrectionReason {
    None,                                   // corrección calculada
    NoBeam,                                 // el haz no se ve en este fotograma
    NoTarget,                               // no hay objeto detectado (ni posición del objeto de la que partir)
    NoCalibration                           // sin calibración utilizable y offset de apuntado distinto de (0, 0): no se puede pasar el offset a píxeles. Con offset (0, 0) no aplica (el punto de apuntado es el objeto)
};

// Detección del haz láser (secundaria en modo Satellite/Stars o principal en modo Beam; estados.md §7.5)
struct LaserBeamOutput {
    bool beam_seen = false;                 // true si el haz se ve en este fotograma o false en caso contrario (estados.md §7.5)
    std::optional<double> tip_x_px;         // Punta del cono, en píxeles del fotograma: marca la posición del láser (ROA, 16/12); no es un centroide. Vacío si beam_seen == false
    std::optional<double> tip_y_px;
    std::optional<double> aim_x_px;         // Punto de apuntado = posición del objeto + offset de apuntado, en píxeles del fotograma (vacío si no hay objeto o calibración para calcularlo)
    std::optional<double> aim_y_px;
    AimOffsetOutput aim_offset_arcsec;      // Copia del offset configurado (por defecto 0, 0), para que el resultado sea autocontenido
    std::optional<calibration::Deviation> correction;   // De la punta al punto de apuntado, en px y en arcsec (dAz·cos El, dEl y dAz de encoder si hay elevación); vacío si correction_reason != None
    CorrectionReason correction_reason = CorrectionReason::NoBeam;   // Por qué no hay corrección: NoBeam (por defecto, coherente con beam_seen = false), NoTarget o NoCalibration (mismo estilo que daz_reason); None si hay corrección
};

// Detección puntual de una estrella de campo (para pintar en pantalla o en modo Stars)
struct StarDetection {
    double x_px;                            // Posición (X,Y) de cada estrella en píxeles del fotograma
    double y_px;
    std::optional<double> fwhm_px;          // Anchura/grosor de la estrella en píxeles (opcional, puede no calcularse)
};

// Métricas sobre el brillo y nitidez del objetivo que estamos siguiendo (ampliable según §5 del contexto)
struct TargetMetrics {
    std::optional<double> fwhm_px;          // Anchura de la mancha de luz del objetivo en píxeles (mide si está borroso)
    std::optional<double> fwhm_arcsec;      // Esa misma anchura pasada a arcosegundos (vacío si no hay escala utilizable)
    std::optional<double> peak_adu;         // Brillo pico del objetivo en ADU: escala RAW8 (0–255) o reescalada 16-bit de dpot (×257, 0–65535)
    bool saturated = false;                 // true si el brillo ha llegado al tope del sensor (white_level) y se ha quemado
};

// Bloque con toda la información del punto de referencia usado y pedido (calibracion.md §4.3 y §11)
struct ReferenceOutput {
    std::string name;                       // Referencia efectivamente usada: "sensor_center", "field_stop", "receiver_axis", "frame_center" o "manual"
    std::optional<std::string> requested_name; // Si calibration_state == ReferenceUnusable, indica la referencia pedida que falló (calibracion.md §11)
    calibration::ParamStatus status;        // Fiabilidad del dato: Confirmed, Measured, Assumed, Pending o Unknown
    calibration::ReferenceOrigin origin;    // De dónde salió: Json, Session, Manual o Derived
    double x_px;                            // Coordenadas (X,Y) de la referencia usada en píxeles de este fotograma (ya recortado y reducido)
    double y_px;
    std::optional<double> radius_px;        // Radio del círculo en píxeles (solo tiene sentido cuando la referencia es el diafragma "field_stop")
};

// Vector de desvío listo para enviar/guardar (construido a partir de TrackedVector y calibration::Deviation)
struct VectorOutput {
    // Desvío en píxeles (convención: posición del objeto - posición de la referencia)
    double dx_px;                           // Diferencia horizontal en píxeles
    double dy_px;                           // Diferencia vertical en píxeles

    // Posición exacta donde se detectó el objetivo en este fotograma (en píxeles del fotograma)
    double centroid_x_px;
    double centroid_y_px;

    // Desvío en ángulos reales del cielo (proveniente de calibration::Deviation / SkyOffset, calibracion.md §11)
    std::optional<double> dAzCosEl_arcsec;  // Desvío horizontal proyectado en el cielo (dAz * cos(El))
    std::optional<double> dEl_arcsec;       // Desvío vertical en elevación (dEl > 0 es hacia arriba, fila de píxel decreciente)
    std::optional<double> dAz_arcsec;       // Giro real del eje acimutal del telescopio (dAzCosEl / cos(El)); vacío si no se puede calcular
    calibration::DazReason daz_reason;      // Explica por qué falta dAz_arcsec (None, ElevationUnavailable, NearZenith, CalibrationWithheld o InvalidInput)
    bool arcsec_unreliable = false;         // true cuando se publican arcsec bajo CalibrationState::MismatchAccepted (estados.md §8 fila 16)

    // Frescura y antigüedad del vector (viene de estados.md §7.1 y §11)
    tracking::Freshness freshness;          // Fresh (recién medido en este fotograma) o Held (último valor bueno congelado)
    std::uint64_t source_frame_index;       // Número del fotograma en el que se midió realmente este vector
    std::uint64_t age_frames;               // Fotogramas transcurridos desde source_frame_index (0 si es Fresh)
    std::optional<double> age_s;            // Segundos transcurridos desde el fotograma de origen (source_frame_index; vacío si no hay hora ni periodo, estados.md §7.1)
    bool stale = false;                     // false por defecto (Requisito (ROA, 05/12): no caduca salvo que se configure stale_after_s/frames)

    // Aviso geométrico pedido en calibracion.md §8.4
    bool far_from_center = false;           // true si se evalúa con los arcsec que ya trae calibration::Deviation (sin convertir; sin sky no se evalúa) y supera el umbral
};

// Caja principal que agrupa todo el resultado de analizar UN fotograma
struct FrameResult {

    // 1. Identificación y hora del fotograma (viene de fuente_fotogramas.md, issue 1)
    std::string camera_id;                      // Cámara que tomó el fotograma ("ASI2600MM" o "ASI585MC")
    tracking::Mode mode;                        // Modo de trabajo activo: Stars (estrellas), Satellite (satélite) o Beam (haz)
    std::uint64_t frame_index;                  // Número secuencial del fotograma (0, 1, 2...)
    std::optional<std::string> timestamp_utc;   // Hora UTC del fotograma en texto ISO-8601 (vacío si no se conoce la hora)
    frame_source::TimeQuality time_quality;     // Fiabilidad de esa hora: "Measured", "Estimated" o "Unknown" (fuente_fotogramas.md §2.1)

    // 2. Estado de la sesión, de la imagen, del seguimiento y de señales externas (viene de estados.md §11)
    tracking::SessionState session_state;       // Estado general: Running (en marcha), Finished (terminada) o Failed (fallo grave)
    tracking::InputStatus input_status;         // Estado de la lectura: Ok, NoImage (corrupto/timeout), Finished o Failed
    tracking::TrackState track_state;           // Estado del seguimiento: Searching, Tracking, Unstable o Lost
    std::uint8_t unstable_causes_mask;          // Máscara de bits con las causas activas de Unstable (estados.md §11)
    std::vector<std::string> unstable_causes;   // Lista legible de causas activas ("MountSignal", "Jump", "Blur", "GlobalChange", "Settling")
    tracking::LostCause lost_cause;             // Motivo de pérdida: None, TargetNotFound, NoImage, SeriesInconsistent o UnstableTimeout
    tracking::MountSignalStatus mount_signal;   // Estado de la señal de la montura: NotConfigured, Inactive o Active (estados.md §6.2)
    bool mount_link_lost = false;               // true si el corte del enlace de la señal de montura supera mount_link_timeout (estados.md §6.2)
    tracking::LaserFiringStatus laser_firing = tracking::LaserFiringStatus::NotConfigured; // Señal informativa opcional de disparo láser (estados.md §6.4, arquitectura.md D7)

    // 3. Contadores y transición de la máquina de estados (viene de estados.md §11)
    tracking::Counters counters;                // Contadores internos (confirm, miss, stable, holdoff, unstable_elapsed, dropped, resets)
    std::optional<tracking::Transition> transition; // Transición de estado ocurrida en este paso (vacío si no hubo cambio de estado)

    // 4. Estado de la calibración y punto de referencia usado (viene de calibracion.md, issue 3)
    calibration::CalibrationState calibration_state;    // Ready, Missing, Mismatch, MismatchAccepted, ReferenceUnusable o InvalidOptions
    bool calibration_provisional = true;                // true mientras el ROA no dé la calibración definitiva del nuevo sistema óptico
    ReferenceOutput reference;                          // Referencia usada (y pedida si hubo ReferenceUnusable)

    // 5. Vector de desvío principal (vacío mientras estamos en Searching y aún no se ha visto nada)
    std::optional<VectorOutput> vector;

    // 6. Campos opcionales / ampliables
    std::optional<TargetMetrics> target_metrics;    // Métricas de brillo y nitidez del objetivo (si se han calculado)
    LaserBeamOutput laser_beam;                     // Detección del haz láser (beam_seen = false si no aparece)
    std::vector<StarDetection> stars;               // Lista de estrellas detectadas (se rellena en modo Stars)

    // 7. Diagnóstico y avisos para el operador (nunca se oculta un problema en silencio)
    tracking::JumpCheck jump_check;             // Criterio de salto aplicado: ArcsecScale, PixelThreshold o Disabled (estados.md §4.5)
    std::vector<std::string> warnings;          // Avisos acumulados en este fotograma (si jump_check == Disabled, siempre incluye aviso)
};

} // namespace result
```

**Valores de `calibration` añadidos **[Decidido, 24/12/2026]**** (los define `calibracion.md` §11; el estado de §12):

- **`CalibrationState::InvalidOptions`:** opciones de enlace imposibles (`reduction_k < 1`, el «error de configuración» de `calibracion.md` §13). Los arcsec se retienen y se publican solo píxeles, como en `Missing` y `Mismatch` (`daz_reason: "CalibrationWithheld"`). `accept_mismatch` no lo salva (`calibracion.md` §12).
- **`DazReason::InvalidInput`:** el centroide o el resultado de la conversión no son finitos (`calibracion.md` §11): no hay dAz y los ángulos en arcsec no se publican. No cambia el estado de la calibración.

**Notas sobre `laser_beam` [Propuesta]** (Requisito (ROA, 16/12/2026): la punta del cono marca la posición del láser y la corrección la lleva al punto de apuntado):

- **Signo de `correction`.** Sigue la convención del contrato (objeto − referencia): la punta hace de «objeto» y el punto de apuntado de «referencia». Es el mismo tipo `calibration::Deviation` que el desvío principal; su `reference_used` es siempre el punto de apuntado. Se calcula con `calibration::deviation_between(punta, punto de apuntado)` (`calibracion.md` §11), y el punto de apuntado, con `calibration::sky_to_px(offset)` sumado a la posición del objeto.
- **Offset de apuntado.** Es un parámetro de la **sesión** (por defecto 0, 0 = sobre el objeto; a veces se dispara algo a la izquierda y abajo), no de la calibración de la cámara. `aim_offset_arcsec` repite el valor usado.
- **Sin corrección.** `correction_reason` dice por qué: sin haz (`NoBeam`), sin objeto detectado ni vector retenido (`NoTarget`) o sin calibración utilizable (`NoCalibration`). `NoCalibration` **solo aplica cuando el offset de apuntado es distinto de (0, 0)**. Con offset (0, 0) y sin calibración utilizable, el punto de apuntado es la posición del objeto y `correction` se publica solo en píxeles (`sky` ausente, `daz_reason: "CalibrationWithheld"`), con `correction_reason` en `None`.
- **Posición del objeto en modo `Beam`.** Se usa la detección del objeto en el mismo fotograma si existe; si no, el último vector retenido (`Held`). Si no hay ninguna de las dos, `correction_reason = NoTarget` (`estados.md` §7.5).

---




## 3. Reglas de serialización JSON (`nlohmann-json`) **[Propuesta]**

- **Convención de nombres:** Todas las claves JSON usan `snake_case` con la unidad explícita (`_px`, `_arcsec`, `_s`), con la única excepción de `dAzCosEl_arcsec`, `dEl_arcsec` y `dAz_arcsec`, que conservan la notación astronómica estándar de `SkyOffset` en `calibracion.md` (§11).

- **Enumerados (`enum class`):** Se serializan como cadenas de texto legibles iguales a su identificador en C++ (por ejemplo, `TimeQuality::Measured` → `"Measured"`, `TrackState::Tracking` → `"Tracking"`, `Freshness::Held` → `"Held"`, `JumpCheck::ArcsecScale` → `"ArcsecScale"`).

- **Campos opcionales (`std::optional`):** Cuando no tienen valor (`std::nullopt`), se serializan explícitamente como `null` para mantener un esquema fijo y predecible tanto para la GUI como para el ROA.

- **Robustez y valores no finitos (**[Decidido]** en `calibracion.md` §13):** La serialización nunca lanza excepciones. Antes de escribir un número en coma flotante en el objeto JSON, se comprueba con `std::isfinite`: cualquier `NaN` o infinito se sustituye por `null` y se registra un aviso en `warnings`.

- **Corrección del haz [Propuesta]:** `laser_beam.correction`, cuando existe, se serializa con las mismas claves de desvío que `vector` (`dx_px`, `dy_px`, `dAzCosEl_arcsec`, `dEl_arcsec`, `dAz_arcsec`, `daz_reason`); `reference_used` no se serializa, porque es siempre el punto de apuntado.

- **Aviso «lejos del centro» (`calibracion.md` §8.4) SUPUESTO:** Se evalúa con los arcsec que ya trae `calibration::Deviation` (sin convertir; si `Deviation` no trae `sky`, no se evalúa y `far_from_center` queda en `false`). Si `|d| > far_from_center_threshold_arcsec` (valor inicial propuesto: `120.0` arcsec, equivalente a 2 arcmin), se marca `vector.far_from_center = true` y se añade un aviso en `warnings`.

---




## 4. Casos límite y comportamiento esperado **[Propuesta]**

| Situación | `input_status` | `track_state` | `vector` | Comportamiento detallado |
| :--- | :--- | :--- | :--- | :--- |
| **Búsqueda inicial** (aún sin detección) | `"Ok"` | `"Searching"` | `null` | No existe ningún vector previo que congelar (**[Decidido]** en `estados.md` §7.3, invariante I3). |
| **Seguimiento normal con calibración lista** | `"Ok"` | `"Tracking"` | Presente (`"Fresh"`) | `age_frames = 0`, `stale = false`, `arcsec_unreliable = false`, ángulos en arcsec rellenos. |
| **Elevación desconocida** (`dAz` no calculable) | `"Ok"` | `"Tracking"` | Presente | `dAzCosEl_arcsec` y `dEl_arcsec` presentes; `dAz_arcsec: null` y `daz_reason: "ElevationUnavailable"`. |
| **Cerca del cénit** (`cos(El) ≈ 0`) | `"Ok"` | `"Tracking"` | Presente | `dAzCosEl_arcsec` y `dEl_arcsec` presentes; `dAz_arcsec: null` y `daz_reason: "NearZenith"`. |
| **Calibración `Missing`, `Mismatch` o `ReferenceUnusable`** | `"Ok"` | `"Tracking"` | Presente | Desvío en píxeles (`dx_px`, `dy_px`) relleno; ángulos en arcsec a `null` y `daz_reason: "CalibrationWithheld"`. En `ReferenceUnusable` mide respecto a `frame_center` e indica `requested_name`. |
| **Calibración `InvalidOptions`** **[Decidido, 24/12/2026]** | `"Ok"` | `"Tracking"` | Presente | Desvío en píxeles (`dx_px`, `dy_px`) relleno; ángulos en arcsec a `null` y `daz_reason: "CalibrationWithheld"`; `calibration_state: "InvalidOptions"` (`calibracion.md` §12). |
| **Centroide o resultado no finitos** **[Decidido, 24/12/2026]** | `"Ok"` | `"Tracking"` | Presente | Ángulos en arcsec a `null` y `daz_reason: "InvalidInput"`; el estado de la calibración no cambia (`calibracion.md` §11). |
| **Modo `Beam`, offset (0, 0), sin calibración** | `"Ok"` | Cualquiera de `"Tracking"`, `"Unstable"` o `"Lost"` | Según el estado | `laser_beam.correction` se publica solo en píxeles (`dx_px`, `dy_px`); ángulos en arcsec a `null` y `daz_reason: "CalibrationWithheld"`; `correction_reason: "None"`. El punto de apuntado es la posición del objeto. Con offset distinto de (0, 0), `correction: null` y `correction_reason: "NoCalibration"`. |
| **Calibración `MismatchAccepted`** | `"Ok"` | `"Tracking"` | Presente | Publica los ángulos en arcsec pero marca `arcsec_unreliable: true` y registra aviso en `warnings`. |
| **Pérdida temporal o maniobra de montura** | `"Ok"` | `"Unstable"` o `"Lost"` | Presente (`"Held"`) | Mantiene siempre congelado el último vector válido incrementando `age_frames` y `age_s` desde `source_frame_index`. Por defecto `stale: false` (no caduca salvo que se configure `stale_after_s`/`stale_after_frames`, **Requisito (ROA, 05/12)**). |
| **Fotograma ilegible / corrupto** | `"NoImage"` | `"Searching"`, `"Tracking"` (1 a N−1 fallos), `"Unstable"` o `"Lost"` | `"Held"` (si ya hubo objetivo confirmado) o `null` (solo en `"Searching"` sin detección previa) | Nunca mezcla ni alterna criterios: en `"Searching"` sin vector previo viaja `null`; una vez confirmado un objetivo (`"Tracking"`, `"Unstable"` o `"Lost"`), conserva siempre el último vector como `"Held"`. Tras N fallos pasa a `"Lost"` (`lost_cause: "NoImage"`). `target_metrics: null`, `laser_beam.beam_seen: false`, `laser_beam.correction: null` (`correction_reason: "NoBeam"`), `stars: []` y aviso en `warnings`. |




### Ejemplo de salida JSON (seguimiento nominal con calibración activa)

> **Cálculo exacto según `calibracion.md` (§2.2 y §3):** Para la cámara `ASI2600MM` a resolución completa (`6248 × 4176` px, centro en `(3123.5, 2087.5)`), escala `1.9325″/px` y giro `roll_deg = -0.76°` (cos(−0.76°) ≈ 0.999912, sin(−0.76°) ≈ −0.013264): con `dx_px = -12.4` px y `dy_px = +8.1` px (la fila crece hacia abajo, dirección `−El`), resulta ux = −23.963″, uy = −15.653″, `dAzCosEl_arcsec = -23.75″` y `dEl_arcsec = -15.97″`. Con elevación El = 45° (cos 45° = 0.70711), `dAz_arcsec = -33.59″`.

```json
{
  "camera_id": "ASI2600MM",
  "mode": "Satellite",
  "frame_index": 42,
  "timestamp_utc": "2026-12-07T18:30:12.450Z",
  "time_quality": "Measured",
  "session_state": "Running",
  "input_status": "Ok",
  "track_state": "Tracking",
  "unstable_causes_mask": 0,
  "unstable_causes": [],
  "lost_cause": "None",
  "mount_signal": "Inactive",
  "mount_link_lost": false,
  "laser_firing": "NotConfigured",
  "counters": {
    "confirm_count": 5,
    "miss_count": 0,
    "stable_count": 0,
    "holdoff_remaining": 0,
    "unstable_elapsed_frames": 0,
    "dropped": 0,
    "resets": 0
  },
  "transition": null,
  "calibration_state": "Ready",
  "calibration_provisional": true,
  "reference": {
    "name": "sensor_center",
    "requested_name": null,
    "status": "Confirmed",
    "origin": "Derived",
    "x_px": 3123.5,
    "y_px": 2087.5,
    "radius_px": null
  },
  "vector": {
    "dx_px": -12.4,
    "dy_px": 8.1,
    "centroid_x_px": 3111.1,
    "centroid_y_px": 2095.6,
    "dAzCosEl_arcsec": -23.75,
    "dEl_arcsec": -15.97,
    "dAz_arcsec": -33.59,
    "daz_reason": "None",
    "arcsec_unreliable": false,
    "freshness": "Fresh",
    "source_frame_index": 42,
    "age_frames": 0,
    "age_s": 0.0,
    "stale": false,
    "far_from_center": false
  },
  "target_metrics": {
    "fwhm_px": 2.2,
    "fwhm_arcsec": 4.25,
    "peak_adu": 41120.0,
    "saturated": false
  },
  "laser_beam": {
    "beam_seen": false,
    "tip_x_px": null,
    "tip_y_px": null,
    "aim_x_px": null,
    "aim_y_px": null,
    "aim_offset_arcsec": { "daz_cos_el": 0.0, "del": 0.0 },
    "correction": null,
    "correction_reason": "NoBeam"
  },
  "stars": [],
  "jump_check": "ArcsecScale",
  "warnings": []
}
```




#### Cómo leer este ejemplo JSON (bloque a bloque)

Este ejemplo muestra un fotograma nominal (n.º 42) en modo seguimiento de satélite, con calibración válida y objetivo detectado sin incidencias:

- **Identificación y tiempo (`camera_id` … `time_quality`):** La imagen proviene de la cámara `ASI2600MM` en modo `Satellite`, corresponde al fotograma `42` y tiene marca temporal UTC medida directamente en captura en vivo con `DegorasASI` (`"Measured"`; en reproducción desde PNG de ASICap la hora saldría de `frame_times.csv` como `"Estimated"`).

- **Estado del seguimiento, sesión y señales (`session_state` … `laser_firing`):** La sesión está activa (`"Running"`), la imagen se leyó bien (`"Ok"`) y el objetivo se está siguiendo con normalidad (`"Tracking"`). No hay causas de inestabilidad ni de pérdida activas, la señal externa de la montura está inactiva (`"Inactive"`), el enlace no se ha perdido (`"mount_link_lost": false`) y la señal futura del láser está sin configurar (`"NotConfigured"`).

- **Contadores y transiciones (`counters`, `transition`):** Se exponen los contadores internos de la máquina de estados (incluidos los fotogramas descartados en `counters.dropped`: `0`) y `transition` es `null` porque en el paso 42 el sistema ya estaba en `Tracking` y no cambió de estado.

- **Calibración y referencia (`calibration_state`, `calibration_provisional`, `reference`):** La calibración está operativa (`"Ready"`), aunque marcada como provisional (`true`) a la espera de los parámetros definitivos del ROA. El desvío se mide respecto al centro completo del sensor (`"sensor_center"` en `(3123.5, 2087.5)`), dato confirmado (`"Confirmed"` en la RASA) y derivado del tamaño del sensor, no guardado en el JSON (`"Derived"`; `calibracion.md` §4.1). Como no hay error de referencia ni es un diafragma circular, `requested_name` y `radius_px` viajan como `null`.

- **Vector de desvío (`vector`):** El centroide se detectó en `(3111.1, 2095.6)`, lo que supone un desvío de `-12.4` px en horizontal y `+8.1` px en vertical (`objeto - referencia`). Aplicando la escala de `1.9325″/px` y el giro de `-0.76°` de `calibracion.md` (con `+Y` apuntando hacia `−El`), equivale a `-23.75″` en `dAz·cos El`, `-15.97″` en `dEl` y `-33.59″` en `dAz` de encoder (`daz_reason: "None"` y `arcsec_unreliable: false`). Al ser `"Fresh"` con `age_frames: 0`, el dato es recién medido en este mismo fotograma (`source_frame_index: 42`) y no está congelado ni lejos del centro (`far_from_center: false`).

- **Métricas ampliables (`target_metrics`, `laser_beam`, `stars`):** El objetivo presenta una anchura (FWHM) de `2.2` px (`4.25″`) y un brillo pico de `41120.0` ADU (`160 × 257`, en escala reescalada de 16 bits de `dpot`) sin saturar (`saturated: false`). No se ha detectado haz láser (`beam_seen: false`, punta y punto de apuntado a `null`, `correction: null` con `correction_reason: "NoBeam"` y `aim_offset_arcsec` en `(0, 0)`) y la lista `stars` está vacía por encontrarse en modo `Satellite`.

- **Diagnóstico y avisos (`jump_check`, `warnings`):** El filtro de saltos bruscos operó usando la escala en arcosegundos (`"ArcsecScale"`) y no hay avisos activos para el operador (`[]`).

---




## 5. Preguntas abiertas para el ROA

1. **Consumo del JSON por el bucle del ROA:** ¿Tienen preferencia por algún nombre de clave concreto o estructura plana/anidada para leer `dAzCosEl_arcsec`, `dEl_arcsec` y `dAz_arcsec` en su sistema de guiado?

2. **Representación de valores ausentes:** ¿Prefieren que los campos no disponibles (como `dAz_arcsec` sin elevación o `vector` en búsqueda) viajen explícitamente como `null` (esquema fijo) o que se omita la clave del objeto JSON?

3. **Umbral de aproximación plana (`far_from_center`):** ¿A partir de cuántos arcosegundos o arcminutos consideran que el desvío pierde precisión lineal y debe activarse el aviso para el operador?

### Internas (las resolvemos nosotros)

1. **Posición del objeto para el punto de apuntado en modo `Beam`.** **Resuelta [Propuesta]**, con lo que propone Manulo en la #75: se usa la detección del objeto en el mismo fotograma si existe; si no, el último vector retenido (`Held`; `estados.md` §7.5). Si no hay ninguna de las dos, `correction_reason = NoTarget`.
