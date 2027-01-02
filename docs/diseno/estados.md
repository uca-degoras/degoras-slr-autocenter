# Contrato de la máquina de estados del seguimiento (`tracking`)

**Estado:** aprobado (PR #13 del oficial, fusionada el 13/12/2026; redactado el 03/12/2026 y actualizado con las respuestas del ROA del 05/12/2026) · **Autor del diseño:** Juan (equipo de imagen y apuntado) · **Revisores:** Ramón y Mireya; opcional: Santi (requisito de robustez, §5)
**Issue:** «Máquina de estados del seguimiento» (issue 4 de `docs/plan-issues.md`), milestone *Fase 1 – Contratos*.
**Requisitos que cubre:** `docs/contexto_proyecto.md` §5 (pérdida de blanco sin excepciones ni cierres; señal de montura) y §6 (estabilidad y máquina de estados).
**Depende de:** el contrato de la fuente de fotogramas (`docs/diseno/fuente_fotogramas.md`: `ReadStatus`, `index`, descartados en `Realtime`), el contrato de calibración (`docs/diseno/calibracion.md`: `CalibrationState`, `DazReason`) y, para el formato de lo que se publica, la issue 2 (contrato de salida, aprobado: `docs/diseno/contrato_salida.md`, PR #32 del oficial). La señal de montura la define la issue 5; la elección del objetivo, las issues 8 (estrella principal), 14 (satélite) y 9 (elección en la interfaz).
**Revisión del 2026-12-03 (tras la primera revisión de Juan).** Pasan a **[Decidido]**: la función pura, el holdoff, `stale_after_frames` y las causas de `Unstable` y `Lost` (salvo `SeriesInconsistent` como causa de `Lost`, que sigue como **[Propuesta]**); M de K opcional y desactivado por defecto, seguir detectando con la señal activa y derivar el tiempo del índice solo con hora `Unknown`; `ReferenceUnusable` con píxeles respecto a `frame_center` (indicando la referencia pedida y el error); el tratamiento de `Corrupt` y `Timeout` de las filas 6 a 8 de §8; el criterio de que un `Timeout` suma 1 al reloj de inestabilidad (el valor sigue siendo SUPUESTO); y los umbrales en píxeles opcionales, con el criterio de salto desactivado **con aviso visible** cuando no hay escala ni umbral en píxeles (§4.5). Siguen como **[Propuesta]** la forma exacta de los campos de §2 (la fija la issue 2), la interfaz de §11 (la revisan Ramón y Mireya) y el candidato «sin usar» en el overlay (issue 9).
**Revisión del 2026-12-05 (revisión de Mireya: QA y pruebas).** (1) Los contadores y la transición de `StepResult` pasan de un comentario a los tipos `Counters` y `Transition` (§11), que son lo que comprueba el test 2 de §13. (2) La candidata trae el desvío completo ya calculado por `calibration` (`calibration::Deviation`, que agrupa el desvío en píxeles, la referencia y el `SkyOffset`; `calibracion.md` §11), porque la máquina nunca convierte (§1); la elevación llega dentro de ese desvío. Cuando cambia la referencia o la calibración, el llamante recalcula el desvío del vector retenido y se lo pasa con `rebind` (§9.2). (3) Se aclara que, al desactivarse la señal, los contadores de `Searching` y `Lost` se reinician a 0 (§6.1).
**Revisión del 2026-12-05 (respuestas del ROA, Jesús Relinque y Ángel Vera).** Se aplican las respuestas a las preguntas de §15: el vector retenido no caduca por defecto y su edad máxima es configurable (§7.1); un corte del enlace de la señal de montura, que será de microsegundos, no interrumpe el procesado: se conserva el último valor y solo se marca si dura más de `mount_link_timeout` (§6.2), con lo que desaparece la causa `MountLinkLost`; el haz no tiene un tiempo normal sin verse y se publica si se ve o no (§7.5); y se recoge la sugerencia del ROA de una futura entrada `laser_firing` (§6.4). Lo que viene de las respuestas se cita como «requisito (ROA, 05/12)»; los nombres y valores nuevos son **[Propuesta]**. La pregunta sobre el estado en cada fotograma sigue abierta, reformulada (§15).
**Revisión del 2026-12-13 (respuesta del ROA).** Jesús Relinque (ROA), tras consultar con Ángel Vera, responde la pregunta 1 de §15: el bucle del ROA recibe el estado del seguimiento de forma continua, haya o no cambios. Se cita como «requisito (ROA, 13/12)». Nuestro resultado por fotograma, siempre con su estado, deja de ser **[Propuesta]** (§14).

**Revisión del 2026-12-14.** Errata de redacción en §6.3: decía que al desactivarse la señal se entra en `Settling` en general; se alinea con la fila 19 de §8, que es la que manda. Sin cambios de comportamiento.

## Cómo leer este documento

Cada decisión lleva una etiqueta, según `docs/diseno/README.md` («Etiquetas de decisión»):

- **[Decidido]**: lo ha decidido Juan de forma explícita.
- **[Propuesta]**: no lo ha decidido Juan. Es una propuesta con su justificación, pendiente de revisión.
- **SUPUESTO**: depende de algo no confirmado por el ROA o no comprobado con datos reales. Se resuelve con la pregunta o el experimento indicado.
- **Requisito (ROA, fecha)**: lo ha pedido o respondido el ROA; se respeta y no se discute aquí.

Todo el pseudocódigo es C++20 sin implementación y no se ha compilado. Los nombres son provisionales. Todos los valores numéricos de los parámetros son **SUPUESTO configurables, a validar en el registro de experimentos** (`docs/experimentos/`) **[Decidido]**.

---

## 1. Propósito y responsabilidades

La máquina de estados decide, fotograma a fotograma, **en qué situación está el seguimiento del objetivo** y **qué valor se puede ofrecer como actual**. Es una capa del núcleo, sin Qt (§8.4 del contexto), que no mueve la montura: el ROA integra la salida en su bucle (§1 del contexto).

**Responsabilidades**

1. Mantener el estado del seguimiento: `Searching`, `Tracking`, `Unstable` y `Lost` (§3).
2. Aplicar las transiciones por eventos y contadores configurables (§4, §5).
3. Dar prioridad absoluta a la señal de montura activa (§6).
4. Decidir qué vector se publica, con su frescura y su edad, y retener el último valor bueno (§7).
5. Reaccionar a los estados de lectura de la fuente y de la calibración **sin excepciones ni cierres** (§8).
6. Reiniciarse cuando cambia algo que hace incomparables los píxeles (§9).

**Fuera de la máquina de estados**

- **Elegir el objetivo** (la estrella principal, el satélite concreto): es de las issues 8, 14 y 9. La máquina recibe por fotograma «**detección candidata del objetivo, o ninguna**» **[Decidido]**.
- Detectar, medir el centroide, evaluar el emborronamiento y el cambio global de la imagen: es del núcleo (§6 del contexto, pasos 1 a 3). La máquina recibe sus resultados.
- Convertir píxeles a arcsec: es de `calibration`. La máquina guarda el resultado, no lo calcula.
- Leer la fuente o decidir qué se hace con un `Fatal`: es del llamante (`fuente_fotogramas.md` §5).
- La señal de montura en sí: formato, simulación y activación a mano son de la issue 5.
- El formato de lo que se publica (JSON): es de la issue 2. Aquí se fija la **semántica**.

---

## 2. Entradas y salidas

La máquina es una **función de transición pura** **[Decidido]**: recibe un `StepInput` por cada intento de lectura y devuelve un `StepResult`. No lee relojes, no lanza hilos y no accede a ficheros, de modo que se prueba con secuencias deterministas (§13).

### 2.1 Entrada por paso

| Campo | Qué es | Origen |
|---|---|---|
| `read` | `ReadStatus` (`Ok`, `Corrupt`, `Timeout`, `EndOfSource`, `Fatal`) | Fuente (`fuente_fotogramas.md` §4) |
| `index` | Índice del fotograma. Los huecos (descartados, corruptos) se ven como saltos | Fuente |
| `time` | Hora del fotograma y su calidad (`TimeQuality`), si existe | Fuente (§2.3 de la fuente) |
| `candidate` | Detección candidata del objetivo o ninguna. Solo con `read = Ok`. Trae el centroide en píxeles del fotograma y su **desvío completo ya calculado** por `calibration` (`calibration::Deviation`, `calibracion.md` §11): desvío en píxeles respecto a la referencia, la referencia usada (y la pedida, si es `ReferenceUnusable`) y el `SkyOffset` (`calibracion.md` §11), ausente si no hay escala utilizable y con `dAz` ausente y su `DazReason` (`calibracion.md` §8.2) si no hay elevación o es `NaN` | Detección (issues 8, 14 y 9) y `calibration` (`to_sky`) |
| `blur_flag`, `global_change_flag` | El fotograma está emborronado o la imagen cambia globalmente (§5) | Análisis de estabilidad del núcleo |
| `series_inconsistent` | El fotograma trae un aviso de que cámara, tamaño, recorte, volteo o formato no coinciden con `SeriesInfo` (`fuente_fotogramas.md` §7). Lo deriva el pipeline, no la fuente: la fuente solo avisa en texto en `warnings`, así que el pipeline compara la cámara, el tamaño, el recorte, el volteo, el formato y el patrón de cada fotograma con la serie enlazada. Ese fotograma no llega al detector **[Decidido, 24/12/2026]** | Pipeline (`core`), a partir de la fuente |
| `mount` | `NotConfigured`, `Inactive` o `Active` (§6), y `mount_link_lost` si el corte del enlace supera `mount_link_timeout` (§6.2) | `mount_signal` (issue 5) |
| `scale` | Escala utilizable en arcsec por píxel del fotograma (tras reducción), o ninguna | `calibration` (`Ready` o `MismatchAccepted`) |
| `calibration` | `CalibrationState` | `calibration` |
| `reset` | Motivo de reinicio, si lo hay (§9) | Llamante |

### 2.2 Salida por paso

| Campo | Qué es |
|---|---|
| `state` | `Searching`, `Tracking`, `Unstable` o `Lost` |
| `cause` | Causas activas de `Unstable` (conjunto) y causa de `Lost` (§3) |
| `vector` | El desvío que se ofrece, con `freshness`, `age_frames`, `age_s` y `stale` (§7). Ausente si nunca hubo uno |
| `input` | `Ok`, `NoImage`, `Finished` o `Failed` |
| `session` | `Running`, `Finished` o `Failed` |
| `mount_signal` | Estado de la señal de montura usado en este paso y si el enlace se dio por perdido (`mount_link_lost`, §6.2) |
| `calibration` | Estado de la calibración, tal como lo da `calibration` |
| `jump_check` | Cómo se evalúa el criterio de salto en este paso (`ArcsecScale`, `PixelThreshold` o `Disabled`) y, si está desactivado, el aviso visible (§4.5) |
| `counters` | `Counters` (§11): confirmaciones, fallos, estables, holdoff pendiente, reloj de inestabilidad, descartados y reinicios |
| `transition` | `Transition` (§11): estado de origen y de destino, causas y reinicio, si hubo transición en este paso (para el registro y la GUI) |

**[Decidido]** la máquina recibe «detección candidata o ninguna». **[Propuesta]** la forma exacta de los campos de §2: la fija el contrato de salida (issue 2).

---

## 3. Estados

### 3.1 Estados del seguimiento **[Decidido]**

| Estado | Qué significa |
|---|---|
| `Searching` | Todavía no hay objetivo confirmado desde el inicio (o desde un reinicio). No hay valor retenido |
| `Tracking` | Objetivo confirmado y medido. Aquí, y solo aquí, hay un vector `Fresh` |
| `Unstable` | Maniobra o inestabilidad: la montura o el haz se mueven, o el fotograma se descarta. El valor queda retenido |
| `Lost` | Se perdió el objetivo (o se agotó la inestabilidad). Último valor congelado, con su edad |

Son los estados de §6 del contexto. La calibración, la fuente y la señal de montura **no son estados** del seguimiento: son campos de contexto ortogonales (`calibration`, `input`, `mount_signal`) **[Decidido]**, porque solo cambian qué se puede publicar, no si se sigue el objetivo.

**Causas de `Unstable`** (conjunto, puede haber varias a la vez) **[Decidido]**: `MountSignal`, `Jump`, `Blur`, `GlobalChange` y `Settling` (espera tras desactivarse la señal y recuento de los `S` fotogramas estables, §4.3). `Unstable` **nunca** va sin causa **[Decidido, 26/12/2026]**. Un corte del enlace de la señal **no** es causa de `Unstable` (§6.2).

**Causas de `Lost`** **[Decidido]**: `TargetNotFound` (los N fallos fueron de no ver el objetivo), `NoImage` (los N fallos fueron todos de `Corrupt` o `Timeout`), `SeriesInconsistent` (los N fallos fueron todos de fotogramas con `series_inconsistent`, §9.3; **[Propuesta]**) y `UnstableTimeout` (se agotó el tiempo en `Unstable`, §4.3).

### 3.2 Ciclo de vida de la sesión **[Decidido]**

El fin de la fuente no es pérdida de blanco, así que va **aparte**, en otro nivel:

| Estado de sesión | Cuándo |
|---|---|
| `Running` | Desde `open()` correcto |
| `Finished` | `EndOfSource` o `request_stop()` |
| `Failed` | `Fatal` |

Con `Finished` o `Failed`, el estado del seguimiento queda **conservado** tal como estaba y los pasos posteriores no lo cambian. `close()` y `open()` de nuevo reinician a `Running` y `Searching` (§9).

### 3.3 Diagrama

```mermaid
stateDiagram-v2
    [*] --> Searching
    Searching --> Tracking: M detecciones coherentes
    Tracking --> Unstable: señal de montura activa (prioridad absoluta)
    Tracking --> Unstable: salto mayor que J, emborronamiento o cambio global
    Unstable --> Tracking: S fotogramas estables con detección
    Tracking --> Lost: N fotogramas sin medida válida
    Unstable --> Lost: N fallos sin causa activa
    Unstable --> Lost: timeout de inestabilidad (UnstableTimeout)
    Lost --> Tracking: M detecciones coherentes y estables
    Searching --> Searching: fallo o inestabilidad reinician la confirmación
    Searching --> Searching: señal activa congela los contadores
    Lost --> Lost: señal activa congela los contadores
    Searching --> Searching: reset
    Tracking --> Searching: reset
    Unstable --> Searching: reset
    Lost --> Searching: reset
```

Sesión, en paralelo a lo anterior:

```mermaid
stateDiagram-v2
    [*] --> Running
    Running --> Finished: EndOfSource o request_stop
    Running --> Failed: Fatal
    Finished --> Running: close y open
    Failed --> Running: close y open
```

---

## 4. Transiciones y parámetros

Todos los contadores cuentan **fotogramas procesados**, no segundos; el tiempo se deriva del índice y del periodo **solo cuando la hora del fotograma es `Unknown`**; si la fuente da hora, se usa esa, con su calidad e incertidumbre, como en `fuente_fotogramas.md` §2.3 **[Decidido]**. Un fotograma `Corrupt`, `Timeout` o descartado no es una medida (§8).

### 4.1 Confirmar: `Searching` → `Tracking` y `Lost` → `Tracking` **[Decidido]**

- Se cuenta `confirm_count`: detecciones **consecutivas** y **coherentes** entre sí. Dos candidatas son coherentes si su distancia es ≤ `confirm_radius_arcsec` (la distancia en píxeles por la escala).
- Una candidata no coherente reinicia la cuenta **con ella como primera** (`confirm_count = 1`).
- Un fotograma sin candidata, o marcado como inestable por emborronamiento o cambio global, pone `confirm_count = 0`.
- Con `confirm_count ≥ M`, pasa a `Tracking` y el fotograma que completa la cuenta ya es `Fresh`.
- Desde `Lost` se exigen además fotogramas estables (los mismos criterios de §5).
- **M de K** (K ≥ M) es un parámetro opcional, **desactivado por defecto** (K = M), por si el satélite débil lo necesita **[Decidido]**.

### 4.2 Perder: `Tracking` → `Lost` **[Decidido]**

- Se cuenta `miss_count`: fotogramas **consecutivos sin medida válida**. Cuentan como fallo: sin candidata y sin marcas de emborronamiento ni cambio global (fila 3a); `Corrupt`; `Timeout`; fotograma con `series_inconsistent`.
- **No** cuentan: los descartados en `Realtime`, los fotogramas inestables por maniobra (se pasa a `Unstable`), incluidos los **sin candidata pero con emborronamiento o cambio global** (fila 3b, D18), y los que llegan con la señal activa.
- Con `miss_count ≥ N`, pasa a `Lost`. La causa es `NoImage` solo si los N fallos fueron todos de `Corrupt` o `Timeout`, y `SeriesInconsistent` solo si fueron todos de `series_inconsistent` (**[Propuesta]**); si no, `TargetNotFound` **[Decidido]**.
- Con 1 a N−1 fallos sigue en `Tracking`, con el último vector bueno `Held` (§7).
- Cualquier fotograma con candidata pone `miss_count = 0`.

### 4.3 Inestabilidad: `Tracking` → `Unstable` → `Tracking` / `Lost`

- **Entrar [Decidido]:** a la **primera** marca de inestabilidad (señal de montura, salto, emborronamiento o cambio global). Es la opción conservadora de §6 del contexto («sin usarlo para el vector»). El fotograma que dispara la entrada no se usa.
- **Salir a `Tracking` [Decidido]:** tras `settle_frames` S fotogramas **estables con detección**. La posición nueva se acepta como la del objetivo: un salto que se queda quieto es el resultado de la maniobra.
- **Holdoff tras la señal [Decidido]:** en `Searching` y `Lost`, al desactivarse la señal los contadores se reinician a 0 (§6.1, fila 19 de §8). En `Unstable`, se esperan `post_signal_holdoff_frames` fotogramas entregados (`Ok`) antes de contar estables. Durante ese tiempo la causa es `Settling` y no se cuentan fallos.
- **`Unstable` nunca va sin causa [Decidido, 26/12/2026]:** `Settling` cubre también el recuento de `settle_frames`, es decir, los fotogramas estables que siguen al holdoff y los que siguen a una entrada por `Jump`, `Blur` o `GlobalChange`, y también los fallos de ese tramo. El fotograma de entrada lleva su propia causa; un fotograma posterior con una causa de imagen lleva esa causa (y `Settling` solo si el holdoff sigue pendiente). Con la señal activa, la causa es `MountSignal`.
- **Fallos en `Unstable`:** con la señal activa o el holdoff pendiente no se cuentan. Sin causa activa, un fotograma sin candidata y sin marcas, `Corrupt`, `Timeout` o con `series_inconsistent` es un fallo y pone `stable_count = 0`; con N fallos pasa a `Lost` (`TargetNotFound`, `NoImage` o `SeriesInconsistent` **[Propuesta]**).
- **Duración máxima [Decidido, D7]:** el reloj de inestabilidad cuenta fotogramas desde la entrada y **se detiene mientras la señal de montura está activa**. Al llegar a `unstable_timeout_frames`, pasa a `Lost` con causa `UnstableTimeout`. El vector `Held` se conserva y nunca se ofrece como actual (`freshness = Held`, §7.1).
  - El reloj avanza por el incremento del `index` entre pasos (los descartados y los corruptos son tiempo transcurrido). Un `Timeout` suma 1 **[Decidido]**. El valor es SUPUESTO: en directo, un `Timeout` equivale a un periodo.

### 4.4 `Lost`: recuperación y caducidad **[Decidido]**

No hay vuelta automática a `Searching`: un satélite LEO que entra en la sombra de la Tierra puede desaparecer durante el resto del pase, y ahí `Lost` es el estado correcto. Se sale por `M` detecciones coherentes y estables (§4.1), o por un reinicio (§9). El valor congelado se mantiene siempre (§5 del contexto) y `Lost` no lo borra (requisito (ROA, 05/12), §7.1); la marca `stale` solo avisa de su antigüedad si hay una edad máxima configurada (§7.1).

### 4.5 Parámetros y valores iniciales

Todos configurables. **SUPUESTO**, a validar en el registro de experimentos **[Decidido]**.

| Parámetro | Estrellas | Satélite | Haz láser | Notas |
|---|---|---|---|---|
| `confirm_frames` M | 3 | 5 | 3 | §4.1 |
| `lose_frames` N | 5 | 10 | sin límite | §4.2. En modo haz no se declara `Lost` por no ver el haz: el ROA no fija un tiempo normal sin verlo (requisito (ROA, 05/12), §7.5); aplicarlo a la máquina así es **[Propuesta]** |
| `jump_threshold_arcsec` J | 5″ | 5″ | 5″ | En arcsec y no en píxeles, porque las dos escalas difieren ×25. 5″ son ~66 px en SFEL y ~2,6 px en la RASA. Una estrella sin seguimiento deriva hasta ~3,6″ por fotograma; hay que medirlo |
| `confirm_radius_arcsec` | = J | = J | = J | Por defecto igual que J |
| `settle_frames` S | 3 | 3 | 3 | §4.3 |
| `post_signal_holdoff_frames` | 3 | 3 | 3 | §4.3 |
| `unstable_timeout_frames` | 40 | 40 | 40 | ≈ 10 s con los periodos medidos (0,24–0,285 s, §3 del contexto) |
| `stale_after_s` | desactivado | desactivado | desactivado | §7.1. Edad máxima del vector retenido: configurable y **desactivada por defecto** (requisito (ROA, 05/12)); los 5 s anteriores eran SUPUESTO |
| `stale_after_frames` | desactivado | desactivado | desactivado | Límite en fotogramas. Con los dos límites definidos, `stale` si se supera cualquiera (O) **[Decidido, 26/12/2026]**; es el único que juzga sin hora ni periodo **[Decidido]**. Desactivado por defecto, como `stale_after_s` (requisito (ROA, 05/12)) |
| `mount_link_timeout` | 1 s | 1 s | 1 s | §6.2. Lo aplica `mount_signal`, no la máquina. **[Propuesta]** |
| `max_gap_for_jump` G | 2 | 2 | 2 | Fotogramas descartados o corruptos a partir de los cuales no se juzga el salto (§5.2) |
| Factor de emborronamiento | 1,5× | 1,5× | 1,5× | Sobre la mediana corriente del FWHM. Pertenece al análisis de estabilidad del núcleo |
| Métrica de cambio global | — | — | — | Sin valor: a medir |

**Parámetros imposibles [Decidido, 24/12/2026].** Un parámetro con un valor imposible (por ejemplo `confirm_frames` < 1 o un umbral no finito) se corrige y se avisa en `warnings` de cada resultado; nunca se cierra ni se calla.

**Sin escala utilizable [Decidido].** Con la calibración `Missing`, `Mismatch` sin aceptar o `ReferenceUnusable` no hay escala fiable y no se pueden aplicar los umbrales en arcsec. Entonces:
- Se usan `jump_threshold_px` y `confirm_radius_px`, si están configurados. Son **opcionales** y por cámara (§4.6).
- Si no hay escala **ni** umbral en píxeles, el criterio de salto queda **desactivado** y la coherencia de la confirmación no se comprueba. **Nunca en silencio**: la salida lleva `jump_check = Disabled` y un aviso visible en cada resultado mientras dure (por ejemplo, «criterio de salto desactivado: sin escala ni umbral en píxeles»).
- Siguen valiendo el emborronamiento, el cambio global y la señal de montura.

### 4.6 Configuración de ejemplo

Umbrales en píxeles **por cámara**, equivalentes a 5″ **[Decidido]** (SUPUESTO el valor de 5″, §4.5). Valen para la imagen de resolución completa; con una reducción por k se dividen por k (`calibracion.md` §6).

```json
{
  "tracking": {
    "mode": "stars",
    "jump_threshold_arcsec": 5.0,
    "per_camera": {
      "ASI585MC": { "jump_threshold_px": 66.0, "confirm_radius_px": 66.0 },
      "ASI2600MM": { "jump_threshold_px": 2.6, "confirm_radius_px": 2.6 }
    }
  }
}
```

- ASI585MC (SFEL): 5″ / 0,0758″/px ≈ 66 px. ASI2600MM (RASA): 5″ / 1,9325″/px ≈ 2,6 px.
- Con escala utilizable manda el umbral en arcsec; el de píxeles solo se usa cuando falta la escala.

---

## 5. Criterios de inestabilidad

### 5.1 Qué es un fotograma estable

Un fotograma está marcado como inestable si ocurre **cualquiera** de estas condiciones. Es estable si no ocurre ninguna **[Decidido]** (§6 del contexto, paso 1).

| Causa | Cómo se evalúa | Quién |
|---|---|---|
| `MountSignal` | La señal está activa (§6) | `mount_signal` |
| `Jump` | La distancia del centroide al del fotograma procesado anterior supera J | La máquina (necesita el historial) |
| `Blur` | El FWHM supera el factor sobre la mediana corriente, o el emborronamiento medido | Análisis del núcleo |
| `GlobalChange` | La imagen cambia en bloque (fondo, desplazamiento global) | Análisis del núcleo |

El salto se mide contra el **fotograma anterior procesado con candidata**, no contra el último vector usado. Así, tras una maniobra, un objetivo que se queda quieto en su nueva posición produce saltos pequeños entre fotogramas consecutivos y se considera estable.

### 5.2 Huecos

- Si entre dos fotogramas procesados faltan más de G fotogramas (descartados o corruptos), el salto de ese fotograma **no se juzga** (no hay una referencia comparable en el tiempo). Siguen valiendo los demás criterios.
- Los descartados no son fallos (§4.2). Se cuentan en `counters.dropped` para mostrárselos al operador (issue 9).

### 5.3 Una causa de imagen no es una maniobra

El filtrado por imagen es **complementario** a la señal de montura (§5 del contexto). Si la señal está configurada y activa, manda ella y los criterios de imagen siguen calculándose para el overlay pero **no alimentan los contadores** (§6).

---

## 6. Señal de montura y prioridad

### 6.1 Prioridad absoluta **[Decidido, D9]**

La señal de montura activa fuerza `Unstable` con causa `MountSignal`, **por encima de cualquier criterio de imagen**. Mientras está activa:

- en `Tracking`, se pasa a `Unstable` en ese mismo fotograma, que no se usa;
- en `Unstable`, la causa se mantiene, `stable_count = 0`, el holdoff se reinicia y el reloj de §4.3 se detiene;
- en `Searching` y en `Lost`, los contadores se **congelan** y no hay transición. Al desactivarse la señal se **reinician a 0** (fila 19 de §8), porque las detecciones anteriores a la maniobra no son comparables con las posteriores;
- no se cuentan fallos ni confirmaciones.

La detección se sigue calculando si el presupuesto de ~100 ms lo permite **[Decidido]**, **sin cambiar el estado ni el vector** y sin alimentar los contadores.

### 6.2 Valores por defecto y cortes del enlace **[Decidido, D9]** (los cortes, requisito del ROA; el valor del temporizador, [Propuesta])

| Situación | Se trata como |
|---|---|
| Señal **no configurada** (hoy, §5 del contexto: no existe) | **Inactiva** **[Decidido]** |
| Señal configurada y activa | Activa, con causa `MountSignal` **[Decidido]** |
| Corte del enlace **hasta `mount_link_timeout`** | Se **conserva el último valor recibido** y se sigue procesando (requisito (ROA, 05/12)) |
| Corte **más largo que `mount_link_timeout`** (por defecto 1 s, **[Propuesta]**) | **Inactiva**, y el resultado lo marca (`mount_link_lost = true`, nombre provisional) **[Propuesta]** |

**Requisito (ROA, 05/12/2026, Jesús Relinque y Ángel Vera):** los cortes del enlace serán de microsegundos y el algoritmo debe seguir. Por eso un corte **no** es inestabilidad: desaparece la causa `MountLinkLost`, y se sustituye el valor por defecto anterior (tratar el enlace perdido como montura activa), que era SUPUESTO.

- El temporizador lo mide `mount_signal` (con reloj inyectable en las pruebas); la máquina solo recibe el valor y el indicador `mount_link_lost` (§2.1).
- **[Propuesta]** Si el último valor era `Active` y el corte supera `mount_link_timeout`, se trata como una desactivación de la señal (fila 21 de §8). Es la consecuencia de la regla anterior; se valida con el ROA cuando exista la señal (§15, internas).

### 6.3 Al desactivarse

Al pasar de activa a inactiva (fila 19 de §8): en `Unstable`, la máquina entra en `Settling` durante `post_signal_holdoff_frames` fotogramas entregados y después cuenta `settle_frames` estables (§4.3); en `Searching` y `Lost`, los contadores se reinician a 0; en `Tracking` no aplica, porque con la señal activa no se está en `Tracking`. El formato de la señal y cuándo se desactiva son de la issue 5 (`senales_externas.md`, en revisión, que propone desactivarla al terminar de mover): la definición la propone el equipo (requisito (ROA, 05/12)).

### 6.4 Entrada futura `laser_firing`

El ROA confirma (05/12) que no hay un tiempo normal sin ver el haz (§7.5). Para saber cuándo es **esperable** verlo, se prevé una entrada opcional `laser_firing` («el láser está disparando»), análoga a la señal de montura, con su propio tipo de estado. La idea es una sugerencia del ROA (05/12: «se podría hacer lo mismo que con la montura»). **[Propuesta]** el nombre, el valor por defecto `NotConfigured` y que sea **solo informativa**: se publica junto al resultado y **no cambia el estado del objetivo** ni tiene prioridad sobre nada. La definirá el equipo con el ROA cuando exista. Vive en el módulo de señales externas (arquitectura, issue 6).

---

## 7. Qué se publica en cada estado

### 7.1 Un solo vector con frescura **[Decidido, D10]**

La salida lleva **un solo** `vector` con `freshness` (`Fresh` o `Held`), edad y `stale`. El bucle del ROA solo debe actuar con `freshness = Fresh`. El formato exacto es de la issue 2.

| Campo | Significado |
|---|---|
| `vector` | Desvío en píxeles y, si la calibración lo permite, en arcsec (los de `calibracion.md`: `dAzCosEl`, `dEl`, `dAz` con su `DazReason`). Guarda también el centroide en píxeles y la referencia usada |
| `freshness` | `Fresh`: medido en este fotograma. `Held`: el último bueno, congelado |
| `source_frame_index` | Índice del fotograma del que sale el vector |
| `age_frames` | `index` actual − `source_frame_index`. Cuenta también los descartados y los corruptos |
| `age_s` | Opcional. De la hora del fotograma si su calidad no es `Unknown` (la que da la fuente, con su incertidumbre); solo si es `Unknown`, `age_frames` × periodo configurado **[Decidido]**; si no hay ninguno, ausente |
| `stale` | `true` cuando `age_s` supera `stale_after_s` **o** `age_frames` supera `stale_after_frames`: con los dos límites definidos basta con que se supere uno (O) **[Decidido, 26/12/2026]**; con uno solo, ese; sin `age_s` (hora desconocida y sin periodo), solo juzga el de fotogramas. **Solo si esa edad máxima está configurada**. Por defecto está desactivada y `stale` es siempre `false` (requisito (ROA, 05/12)) |

**Vector retenido (requisito (ROA, 05/12/2026)).** Según el ROA, una vez detectado el satélite la posición se mantiene aunque no se encuentre. Por eso: (1) el `Held` **no caduca por defecto**; la edad máxima (`stale_after_s` y `stale_after_frames`, cualquiera de los dos o ambos; con ambos caduca el primero que se supere) es un parámetro configurable, **desactivado por defecto** (§4.5); (2) `Lost` se sigue declarando tras N fallos (§4.2) y **no borra el vector** (§4.4); (3) para basura espacial el ROA admite el mismo criterio o uno configurable, que es el parámetro anterior. `freshness` sigue distinguiendo lo medido (`Fresh`) de lo retenido (`Held`) (D10).

### 7.2 Por estado

| Estado | `vector` | `freshness` | Edad |
|---|---|---|---|
| `Searching` | Ausente | — | — |
| `Tracking`, con medida | Actual | `Fresh` | 0 |
| `Tracking`, con 1 a N−1 fallos | Último bueno | `Held` | Crece |
| `Unstable` | Último bueno | `Held` | Crece |
| `Lost` | Último bueno (ausente si nunca hubo uno) | `Held` | Crece |

El centroide candidato o el de un fotograma inestable se puede dibujar en el overlay como «sin usar» (§6 del contexto), pero **no entra en el `vector`**. Dibujarlo como «sin usar» es **[Propuesta]**: es diseño de la interfaz (issue 9).

### 7.3 Invariantes **[Decidido: pruebas obligatorias]**

Cada uno es una prueba obligatoria (§13):

1. **I1.** `Fresh` solo en `Tracking`, con medida de este fotograma y edad 0.
2. **I2.** En `Unstable` y `Lost`, el `vector` no cambia salvo su edad (y `stale`).
3. **I3.** Sin valor previo (primera búsqueda), el `vector` está **ausente**, nunca a cero.
4. **I4.** Un `Held` conserva sus arcsec tal como se calcularon: no se recalculan solos entre fotogramas. Solo un cambio de referencia o de calibración los sustituye: lo recalcula el llamante y lo pasa con `rebind` (§9.2).
5. **I5.** Con la señal de montura activa nunca se ofrece un vector `Fresh`. Un `Held` pasa a `stale` solo si hay una edad máxima configurada y se supera (§7.1).
6. **I6.** Ningún `vector` publicado contiene NaN o infinito.

### 7.4 Calibración y publicación

La calibración solo cambia **qué campos** hay, no el estado (§8). Con `Missing`, `Mismatch` o `ReferenceUnusable`, el `vector` se publica en píxeles, sin arcsec. La referencia usada y su estado se indican siempre (`calibracion.md` §4.3).

### 7.5 Haz láser: visto o no visto

Requisito (ROA, 05/12/2026): no hay un tiempo normal sin ver el haz, así que **no hay límite de tiempo** ni pérdida por no verlo. En cada resultado se publica **si el haz se ve o no** (campo provisional `beam_seen`; la forma exacta es de la issue 2) y, si se ve, su posición. En modo estrellas o satélite el haz es una detección secundaria que nunca cambia el estado del objetivo (§10). **[Propuesta]** En modo haz, el haz es el objetivo: no se declara `Lost` por no verlo (`lose_frames` sin límite, §4.5). En modo haz, `Unstable` sigue teniendo su tiempo máximo (§4.3): el haz puede acabar en `Lost` por `UnstableTimeout`. Es inestabilidad, no «no ver el haz», así que no contradice lo anterior.

---

## 8. Fuente y calibración: eventos × estados

Esta tabla es **completa**: cada fila tiene una celda explícita en cada estado (sin «igual que»). «Contadores» son `confirm_count`, `miss_count`, `stable_count`, el holdoff y el reloj de §4.3. Todas las celdas se prueban una a una (§13, test 2).

La **señal de montura** (filas 4, 8, 19 y 21) se evalúa **antes** que el resultado de lectura: manda ella (§6).

| # | Evento | `Searching` | `Tracking` | `Unstable` | `Lost` |
|---|---|---|---|---|---|
| 1 | `Ok` con candidata, señal inactiva, fotograma estable (salto ≤ J o sin referencia, sin emborronamiento ni cambio global) | `confirm_count` + 1 (si es coherente con la anterior; si no, reinicia en 1). Con `M`, pasa a `Tracking` y el fotograma ya es `Fresh`. Sin vector hasta entonces | Sin cambio de estado. `vector` `Fresh` con esta medida, edad 0. `miss_count` = 0 | Con holdoff pendiente: holdoff − 1, no cuenta. Si no: `stable_count` + 1; `miss_count` = 0; con `S`, pasa a `Tracking` y el fotograma ya es `Fresh`. `vector` sigue `Held` hasta entonces. El reloj de §4.3 avanza En `Unstable` la causa nunca queda vacía: `Settling` cubre el holdoff y el recuento de `S` **[Decidido, 26/12/2026]**. | `confirm_count` + 1 (si es coherente; si no, reinicia en 1). Con `M`, pasa a `Tracking` y el fotograma ya es `Fresh`. `vector` `Held` hasta entonces |
| 2 | `Ok` con candidata, señal inactiva, fotograma marcado inestable (salto > J, emborronamiento o cambio global) | Salto: `confirm_count` = 1 con esta como primera. Emborronamiento o cambio global: `confirm_count` = 0. Sin cambio de estado y sin vector | Pasa a `Unstable` con la causa que corresponda (`Jump`, `Blur`, `GlobalChange`). El fotograma no se usa. `miss_count` = 0. `vector` pasa a `Held` | Sin cambio de estado. `stable_count` = 0. Se actualizan las causas activas. `miss_count` = 0. El reloj avanza. Con holdoff pendiente: holdoff − 1, como en las filas 1, 3 y 5 **[Decidido, 24/12/2026]** | Salto: `confirm_count` = 1. Emborronamiento o cambio global: `confirm_count` = 0. Sin cambio de estado. `vector` `Held` |
| 3a | `Ok` sin candidata y sin marcas (ni emborronamiento ni cambio global), señal inactiva | `confirm_count` = 0. Sin cambio de estado y sin vector | `miss_count` + 1. `vector` `Held` (el último bueno). Con `N`, pasa a `Lost` (`TargetNotFound`, o `NoImage` si todos fueron de falta de imagen) | Con holdoff pendiente: holdoff − 1, sin fallo. Si no: `miss_count` + 1 y `stable_count` = 0; con `N`, pasa a `Lost`. El reloj avanza. `vector` `Held` Causa `Settling` **[Decidido, 26/12/2026]**. | `confirm_count` = 0. Sin cambio de estado. `vector` `Held` |
| 3b | `Ok` sin candidata, con emborronamiento o cambio global, señal inactiva (fotograma de maniobra, no fallo) **[Decidido, 02/01/2027]** | `confirm_count` = 0. Sin cambio de estado y sin vector | Pasa a `Unstable` con la causa `Blur` o `GlobalChange` (las que estén marcadas). El fotograma no se usa. `miss_count` = 0. `vector` pasa a `Held` | Sin cambio de estado. `stable_count` = 0. Se actualizan las causas activas (`Blur`, `GlobalChange`; con holdoff pendiente, también `Settling`). `miss_count` = 0. El reloj avanza. Con holdoff pendiente: holdoff − 1, como en la fila 2. `vector` `Held` | `confirm_count` = 0. Sin cambio de estado. `vector` `Held` |
| 4 | `Ok` (con o sin candidata) con señal activa | Contadores congelados. Sin cambio de estado. Sin vector. La candidata solo se dibuja | Pasa a `Unstable` con causa `MountSignal`. El fotograma no se usa. `miss_count` = 0, como en la fila 2 **[Decidido, 24/12/2026]**. `vector` `Held` | Sin cambio de estado. Causa `MountSignal`. `stable_count` = 0, holdoff reiniciado, reloj de §4.3 **detenido**. Sin fallos. `vector` `Held` | Contadores congelados. Sin cambio de estado. `vector` `Held` (`stale` solo si hay edad máxima configurada, §7.1) |
| 5 | `Ok` con `series_inconsistent`, señal inactiva | `confirm_count` = 0. Sin cambio de estado. Sin vector | `miss_count` + 1 (fallo, causa `SeriesInconsistent`). `vector` `Held`. Con `N`, pasa a `Lost` (`SeriesInconsistent` si todos los fallos lo fueron) | Con holdoff pendiente: holdoff − 1. Si no: `miss_count` + 1 y `stable_count` = 0; con `N`, pasa a `Lost` (`SeriesInconsistent` si todos los fallos lo fueron). El reloj avanza. `vector` `Held` Causa `Settling` **[Decidido, 26/12/2026]**. | `confirm_count` = 0. Sin cambio de estado. `vector` `Held` |
| 6 | `Corrupt`, señal inactiva | Neutro: contadores sin cambio. `input` = `NoImage`. Sin vector | `miss_count` + 1 (fallo de falta de imagen). `input` = `NoImage`. `vector` `Held`. Con `N`, pasa a `Lost` | Con holdoff pendiente: neutro. Si no: `miss_count` + 1 y `stable_count` = 0; con `N`, pasa a `Lost`. El reloj avanza por el salto de `index`. `input` = `NoImage`. `vector` `Held` Causa `Settling` **[Decidido, 26/12/2026]**. | Neutro: contadores sin cambio. `input` = `NoImage`. `vector` `Held` |
| 7 | `Timeout` (directo), señal inactiva | Neutro. `input` = `NoImage`. Sin vector | `miss_count` + 1. `input` = `NoImage`. `vector` `Held`. Con `N`, pasa a `Lost` | Con holdoff pendiente: neutro. Si no: `miss_count` + 1 y `stable_count` = 0; con `N`, pasa a `Lost`. El reloj suma 1 (SUPUESTO). `input` = `NoImage`. `vector` `Held` Causa `Settling` **[Decidido, 26/12/2026]**. | Neutro. `input` = `NoImage`. `vector` `Held` |
| 8 | `Corrupt` o `Timeout` con señal activa | Contadores congelados. Sin cambio de estado. `input` = `NoImage`. Sin vector | Pasa a `Unstable` con causa `MountSignal`. `input` = `NoImage`. `vector` `Held` | Sin cambio de estado. `stable_count` = 0, holdoff reiniciado, reloj detenido. `input` = `NoImage`. `vector` `Held` | Contadores congelados. Sin cambio de estado. `input` = `NoImage`. `vector` `Held` |
| 9 | Fotogramas descartados antes de este (`Realtime`; k = número de descartados, k > 0) | Neutros: contadores sin cambio. `counters.dropped` + k. Si el hueco supera G, no se juzga el salto | Neutros: sin fallos. `counters.dropped` + k. `age_frames` crece por el salto de `index`. Si el hueco supera G, no se juzga el salto | Neutros: sin fallos. `counters.dropped` + k. El reloj avanza por el salto de `index`. Si el hueco supera G, no se juzga el salto | Neutros: sin cambio de contadores. `counters.dropped` + k. `age_frames` crece. Si el hueco supera G, no se juzga el salto |
| 10 | `EndOfSource` o `request_stop()` | Sesión `Finished`. Estado `Searching` conservado. `input` = `Finished`. Sin vector. Los pasos posteriores no cambian nada | Sesión `Finished`. Estado `Tracking` conservado. `input` = `Finished`. `vector` conservado, con su frescura | Sesión `Finished`. Estado `Unstable` conservado. `input` = `Finished`. `vector` `Held` conservado | Sesión `Finished`. Estado `Lost` conservado. `input` = `Finished`. `vector` `Held` conservado |
| 11 | `Fatal` | Sesión `Failed`. Estado `Searching` conservado. `input` = `Failed`. Sin vector. Hay que cerrar y reabrir | Sesión `Failed`. Estado `Tracking` conservado. `input` = `Failed`. `vector` conservado, con su edad. Cerrar y reabrir | Sesión `Failed`. Estado `Unstable` conservado. `input` = `Failed`. `vector` `Held` conservado. Cerrar y reabrir | Sesión `Failed`. Estado `Lost` conservado. `input` = `Failed`. `vector` `Held` conservado. Cerrar y reabrir |
| 12 | Reinicio (`open()` nuevo, cambio de modo o de geometría, orden del operador; §9) | Se queda en `Searching`; contadores a 0; `resets` + 1 | Pasa a `Searching`; contadores a 0; vector retenido descartado; `resets` + 1 | Pasa a `Searching`; contadores a 0; vector retenido descartado; `resets` + 1 | Pasa a `Searching`; contadores a 0; vector retenido descartado; `resets` + 1 |
| 13 | Cambia la referencia o los valores de calibración (sin cambio de geometría; §9.2) | No hay vector que recalcular. Sin cambio de estado | Sin cambio de estado. El llamante recalcula el desvío desde el centroide y lo pasa con `rebind`; la máquina solo lo reemplaza en el `Held` (§9.2) | Sin cambio de estado. El llamante recalcula el desvío y lo pasa con `rebind`; la máquina solo lo reemplaza en el `Held` | Sin cambio de estado. El llamante recalcula el desvío y lo pasa con `rebind`; la máquina solo lo reemplaza en el `Held` |
| 14 | Calibración `Missing` | Sin cambio de estado. Solo píxeles respecto a `frame_center`; referencia indicada | Sin cambio de estado. `vector` en píxeles, sin arcsec; referencia indicada | Sin cambio de estado. `Held` en píxeles, sin arcsec | Sin cambio de estado. `Held` en píxeles, sin arcsec |
| 15 | Calibración `Mismatch` | Sin cambio de estado. Píxeles; arcsec retenidos | Sin cambio de estado. `vector` en píxeles; arcsec retenidos | Sin cambio de estado. `Held` en píxeles; arcsec retenidos | Sin cambio de estado. `Held` en píxeles; arcsec retenidos |
| 16 | Calibración `MismatchAccepted` | Sin cambio de estado. Arcsec publicados y marcados como no fiables | Sin cambio de estado. `vector` con arcsec marcados | Sin cambio de estado. `Held` con arcsec marcados | Sin cambio de estado. `Held` con arcsec marcados |
| 17 | Calibración `ReferenceUnusable` | **No impide arrancar** [Decidido]. Se trata como `Missing`: solo píxeles, error de configuración visible. Sin cambio de estado | Igual: solo píxeles, error visible. Sin cambio de estado | Igual: `Held` en píxeles, error visible. Sin cambio de estado | Igual: `Held` en píxeles, error visible. Sin cambio de estado |
| 18 | Sin elevación (o `NaN`): la candidata llega con `SkyOffset` sin `dAz` y con `DazReason` (`ElevationUnavailable`, `calibracion.md` §8.2 y §13) | Sin cambio de estado. `dAz` ausente con `DazReason` | Sin cambio de estado. `dAz` ausente con `DazReason` | Sin cambio de estado. `dAz` ausente con `DazReason` | Sin cambio de estado. `dAz` ausente con `DazReason` |
| 19 | La señal de montura se desactiva | Reanuda los contadores desde 0 (`confirm_count` = 0) | No aplica (no se está en `Tracking` con la señal activa) | Inicia el holdoff (`Settling`); el reloj de §4.3 reanuda. El fotograma de la desactivación inicia el holdoff pero no lo consume; mientras la señal está activa el holdoff queda cargado entero; y se olvida la candidata anterior, para que el primer fotograma tras la maniobra no cuente como salto **[Decidido, 24/12/2026]** | Reanuda los contadores desde 0 (`confirm_count` = 0) |
| 20 | Señal no configurada | Se trata como inactiva: sin efecto | Se trata como inactiva: sin efecto | Se trata como inactiva: sin efecto | Se trata como inactiva: sin efecto |
| 21 | Corte del enlace de la señal de montura (§6.2) | Hasta `mount_link_timeout`: se conserva el último valor y se sigue procesando; el corte no cambia el estado ni los contadores. Más allá: se trata como inactiva (si estaba activa, como la fila 19: reanuda los contadores desde 0) y `mount_link_lost` = `true` | Hasta `mount_link_timeout`: se conserva el último valor y se sigue procesando; el corte no cambia el estado ni el vector. Más allá: se trata como inactiva (ya lo estaba, pues con la señal activa no se está en `Tracking`) y `mount_link_lost` = `true`; sin cambio de estado | Hasta `mount_link_timeout`: se conserva el último valor y se sigue procesando; el corte no cambia el estado. Más allá: si el último valor era activo, equivale a su desactivación (fila 19: inicia el holdoff, `Settling`); si no, sin efecto; `mount_link_lost` = `true` | Hasta `mount_link_timeout`: se conserva el último valor y se sigue procesando; el corte no cambia el estado ni el vector. Más allá: se trata como inactiva (si estaba activa, como la fila 19: reanuda los contadores desde 0) y `mount_link_lost` = `true` |

**Notas de la tabla**

- **[Decidido, 24/12/2026]** la fila 12 (reinicio): el mismo fotograma se procesa ya en la serie nueva, la sesión vuelve a `Running` y la transición se emite siempre, también desde `Searching`.
- **[Decidido]** la fila 17: `ReferenceUnusable` se trata como `Missing`, sin impedir el arranque ni cerrar la aplicación, con el error de configuración visible. **Nunca se cambia de referencia en silencio.** Los píxeles se dan respecto a `frame_center`, como en `Missing` (`calibracion.md` §12), y la salida indica siempre el nombre de la referencia **pedida** y no usable, la referencia usada y el error (`calibracion.md` §4.3).
- **[Decidido]** la fila 9 (descartados neutros), la fila 4 (señal activa), la prioridad de §6 y las filas 6 a 8 tal como están: `Corrupt` y `Timeout` son fallo en `Tracking` (D5), neutros en `Searching` y `Lost`, y en `Unstable` son fallo salvo con la señal activa o el holdoff pendiente.
- **[Decidido, 02/01/2027]** la fila 3b: un `Ok` sin candidata pero con `blur_flag` o `global_change_flag` se trata como la fila 2 sin el caso de salto, y no como fallo (D18). Sin marcas sigue la fila 3a. Con la señal activa manda la fila 4. Un `Ok` con `series_inconsistent` sigue en la fila 5 aunque traiga marcas (SUPUESTO). Un centroide o un desvío no finito cuenta como «sin candidata» (§11), y con marcas también es 3b (SUPUESTO).
- El reloj de §4.3 avanza en todos los pasos de `Unstable` **salvo** con la señal activa (filas 4 y 8).
- `Fatal` y `EndOfSource` **no** pasan a `Lost`: no son pérdida de blanco (§3.2).

---

## 9. Reinicios

Qué cambia durante una sesión y qué hace la máquina **[Decidido, D11 y D14]**:

### 9.1 Reinicio a `Searching`

Cuando cambia algo que hace **incomparables los píxeles** (o un cambio de modo), se vuelve a `Searching`, con los contadores a cero, el vector retenido descartado, `resets` + 1 y un `reset_reason` registrado:

- una nueva `open()` o una serie nueva (cámara, tamaño, recorte, volteo, `bin`, formato de píxel, `reduction_k`);
- un cambio de modo (estrellas, satélite, haz);
- un reinicio explícito del operador.

### 9.2 Sin reinicio: el llamante recalcula el desvío **[Propuesta]**

No reinicia. La máquina **nunca convierte** (§1): el llamante (`core`) recalcula con `calibration` el desvío del vector retenido, a partir de su centroide en píxeles (que `TrackedVector` expone), y se lo pasa a la máquina con `rebind(Deviation)`. La máquina solo **reemplaza el desvío del `Held`**: la frescura, la edad y el índice de origen no cambian, y sin `Held` no hace nada. Se recalcula cuando cambia:

- el cambio del punto de referencia (nombre, `manual_reference`, medida de sesión del diafragma);
- la recarga del JSON de calibración con valores nuevos.

Mover el punto de referencia en la GUI es normal y no debe tirar el seguimiento. Si el recálculo cambia el estado de la calibración (por ejemplo a `Mismatch`), el desvío que recibe la máquina ya viene sin arcsec; la máquina de estados no cambia.

### 9.3 Discrepancia dentro de una serie

La fuente no emite un `SeriesInfo` nuevo a mitad de serie: solo avisa en `warnings` de ese fotograma (`fuente_fotogramas.md` §7), y un cambio de tamaño llega como `Corrupt`. **[Decidido, D11]** ese fotograma **no se usa**: cuenta como fallo (§4.2) con causa `SeriesInconsistent`. **No se vuelve a enlazar solo**, porque `calibracion.md` §5.3 descarta la compensación automática del volteo.

---

## 10. Diferencias por modo

**Una sola máquina con parámetros por modo [Decidido, D13].** Los tres modos son **excluyentes** en cuanto a objetivo principal **[Decidido]**: la máquina sigue un solo objetivo. En modo satélite, el haz es una **detección secundaria** que nunca cambia el estado del objetivo; no hace falta que satélite y haz vayan como modos simultáneos.

| Modo | Objetivo | Diferencias |
|---|---|---|
| Estrellas | La estrella principal (fuente quieta respecto al cielo) | M y N pequeños (3 y 5). Elegir la estrella principal queda fuera (issues 8, 14 y 9). `Searching` puede depender del plate solving. **[Propuesta]** El plate solving se ejecuta en el hilo de procesado, pero no en cada fotograma: solo al buscar la placa o al perderla. Es una consecuencia del requisito de ~100 ms por fotograma con 4–5 s de arranque aceptables (contexto §5), no un requisito en sí |
| Satélite | El satélite, relativo al centro de la cámara (§5 del contexto) | M y N mayores (5 y 10), para no confirmar con una estrella o un objeto que cruza. Puede desaparecer: un satélite LEO que entra en sombra no reaparece en el resto del pase. Por eso desde `Lost` solo se vuelve a `Tracking` por M confirmaciones (§4.1); no hay vuelta automática a `Searching` (§4.4). Rige también para basura espacial (ROA, 05/12; contexto §5): el vector retenido sigue el mismo criterio o uno configurable (§7.1) |
| Haz láser | El haz, cuando es el modo elegido | Intermitente (§5 del contexto: «no siempre se verá»; más difícil en SFEL). Sin límite de tiempo sin ver el haz (requisito (ROA, 05/12)): se publica si se ve o no (§7.5) y no se declara `Lost` por no verlo (**[Propuesta]**, `lose_frames` sin límite, §4.5). En modo satélite o estrellas, el haz es detección secundaria y se añade a la salida si se ve |

El umbral de salto está en arcsec en todos los modos (§4.5), porque las escalas de las dos cámaras difieren ×25. El seguimiento sidéreo de la montura **se ve en las imágenes**, así que no se pregunta al ROA.

---

## 11. Interfaz **[Propuesta]** (pendiente de la revisión de Ramón y Mireya)

C++20, sin implementación, nombres provisionales. Reutiliza `calibration::CalibrationState`, `calibration::SkyOffset` y `calibration::Deviation` (`calibracion.md` §11) y `frame_source::ReadStatus`. Ninguna función lanza.

```cpp
namespace tracking {

enum class TrackState { Searching, Tracking, Unstable, Lost };
enum class SessionState { Running, Finished, Failed };
enum class Mode { Stars, Satellite, Beam };
enum class MountSignalStatus { NotConfigured, Inactive, Active };   // §6; el corte del enlace va aparte (mount_link_lost, §6.2)
enum class Freshness { Fresh, Held };
enum class InputStatus { Ok, NoImage, Finished, Failed };
enum class LostCause { None, TargetNotFound, NoImage, SeriesInconsistent, UnstableTimeout };
enum class JumpCheck { ArcsecScale, PixelThreshold, Disabled };   // §4.5: Disabled siempre con aviso visible

// Conjunto de causas de Unstable (máscara de bits).
enum class UnstableCause : std::uint8_t {
    MountSignal = 1, /* 2: libre (era MountLinkLost) */ Jump = 4, Blur = 8, GlobalChange = 16, Settling = 32
};

enum class ResetReason { NewSeries, ModeChange, GeometryChange, Operator };

// Desvío completo que produce calibration (calibration::Deviation, calibracion.md §11): la máquina nunca convierte (§1).
struct Candidate { double x_px, y_px; calibration::Deviation deviation; };   // centroide en píxeles del fotograma (reducido si reduction_k > 1)

struct Params {                                       // §4.5; valores iniciales por modo, todos SUPUESTO
    int confirm_frames, settle_frames, post_signal_holdoff_frames;
    std::optional<int> lose_frames;                   // vacío = sin límite (modo haz, §4.5 y §7.5)
    int unstable_timeout_frames, max_gap_for_jump;
    double jump_threshold_arcsec, confirm_radius_arcsec;
    std::optional<int> stale_after_frames;            // vacío = sin límite (requisito ROA 05/12; §7.1)
    std::optional<double> stale_after_s;              // vacío = sin límite
    std::optional<double> jump_threshold_px, confirm_radius_px;     // sin escala utilizable (§4.5)
    std::optional<double> frame_period_s;             // vacío = sin periodo: age_s queda ausente con hora Unknown (§7.1) **[Decidido, 24/12/2026]**
};

struct StepInput {
    frame_source::ReadStatus read;
    std::uint64_t index;
    std::optional<frame_source::FrameTime> time;
    std::optional<Candidate> candidate;               // solo con read == Ok
    bool blur_flag = false, global_change_flag = false;
    bool series_inconsistent = false;
    MountSignalStatus mount = MountSignalStatus::NotConfigured;
    bool mount_link_lost = false;                     // corte del enlace > mount_link_timeout (§6.2)
    std::optional<double> scale_arcsec_per_px;        // ausente: sin escala utilizable
    calibration::CalibrationState calibration;
    std::optional<ResetReason> reset;
};

struct TrackedVector {
    double centroid_x_px, centroid_y_px;              // expuesto: el llamante recalcula el desvío desde aquí (§9.2)
    calibration::Deviation deviation;                 // sky ausente si se retienen arcsec (§7.4)
    Freshness freshness;
    std::uint64_t source_frame_index;
    std::uint64_t age_frames;
    std::optional<double> age_s;
    bool stale;
};

// Contadores y transición [Propuesta]: lo que comprueba el test 2 de §13 y lo que se registra y se ve en la GUI.
struct Counters {
    int confirm_count, miss_count, stable_count, holdoff_remaining;
    std::uint64_t unstable_elapsed_frames, dropped, resets;
};

struct Transition {
    TrackState from, to;
    std::uint8_t unstable_causes;                     // máscara de UnstableCause
    LostCause lost_cause;
    std::optional<ResetReason> reset;
};

struct StepResult {
    TrackState state;
    std::uint8_t unstable_causes;                     // máscara de UnstableCause
    LostCause lost_cause;
    SessionState session;
    InputStatus input;
    bool mount_link_lost;                             // §6.2
    std::optional<TrackedVector> vector;              // ausente si nunca hubo uno (I3)
    JumpCheck jump_check;                             // Disabled -> warnings no vacío, nunca en silencio
    std::vector<std::string> warnings;                // avisos visibles de este paso (§4.5)
    Counters counters;
    std::optional<Transition> transition;             // ausente si no hubo transición en este paso
};

class TrackingMachine {
public:
    TrackingMachine(Mode, Params) noexcept;
    StepResult step(const StepInput&) noexcept;       // función de transición; no lanza
    void rebind(const calibration::Deviation&) noexcept;   // §9.2 [Propuesta]: reemplaza el desvío del Held; sin Held, no hace nada
};

} // namespace tracking
```

- La máquina **nunca** lanza ni cierra la aplicación. Cualquier valor no finito (centroide `NaN`) se trata como «sin candidata» y no llega a la salida **[Decidido]** (§5 del contexto).
- No contiene reloj ni hilos: el tiempo viene en `index` y `time`.

---

## 12. Casos límite

| Caso | Comportamiento |
|---|---|
| Primer fotograma con `Corrupt` | `Searching`, neutro. Sin vector |
| `read()` tras `EndOfSource` | Idempotente: sesión `Finished`, sin cambios (`fuente_fotogramas.md` §7) |
| `Fatal` al abrir | Sesión `Failed`; sin estado de seguimiento útil |
| Centroide `NaN` o infinito | Se trata como «sin candidata» |
| `confirm_frames` = 1 | Válido: pasa a `Tracking` con la primera detección |
| Vector retenido con calibración `Missing` | Solo píxeles; la referencia indicada es `frame_center` |
| Señal activa con sesión `Finished` | El estado se conserva; la sesión manda |
| Señal que cambia en el mismo paso que `Corrupt` | Manda la señal (§6) |
| Reinicio y `Held` | El `Held` se descarta (§9.1), no se muestra mezclado con la serie nueva |
| `stale_after_s` sin hora ni periodo | Solo puede juzgar `stale_after_frames`, si está configurado (§7.1) |
| Corte del enlace de la señal de montura | Hasta `mount_link_timeout`: se conserva el último valor y se sigue procesando. Más allá: se trata como inactiva y se marca `mount_link_lost` (§6.2) |
| Reloj de inestabilidad con la señal activa de forma indefinida | No se agota (§4.3): queda `Unstable` y el vector, `Held` |
| Sin escala ni umbral en píxeles | Criterio de salto desactivado, con `jump_check = Disabled` y aviso visible en cada resultado (§4.5) |
| Cambio de referencia durante `Lost` | El llamante recalcula el desvío del vector retenido y la máquina lo reemplaza con `rebind` (§9.2); el estado no cambia |

---

## 13. Cómo se probará

Los tests siguen la regla del proyecto: datos sintéticos de solución conocida y, si los hay, recortes reales en `tests/data/`. Se compila con ucrt64 y, si es posible, con clang64. La máquina es una función pura, así que las pruebas 1 a 9 no necesitan imágenes.

1. **Transiciones con índices exactos.** Con `MemoryFrameSource` en `Fast` (o directamente con `StepInput` sintéticos): el objetivo presente → ausente → presente. Para M, N y S dados, el test comprueba el **índice exacto** de cada transición (`Searching` → `Tracking` en el M-ésimo, `Tracking` → `Lost` en el N-ésimo fallo, `Lost` → `Tracking` en el M-ésimo).
2. **Tabla de eventos × estados (§8).** Para **cada celda** de §8 (filas 1 a 21, con la 3 partida en 3a y 3b, × 4 estados) hay un test que parte del estado de la columna, aplica el evento de la fila y comprueba el estado siguiente, los `Counters`, la `Transition`, `freshness` y la edad. Una celda sin test no se considera cubierta.
3. **Invariantes de la salida (I1 a I6, §7.3), obligatorios [Decidido].** Se comprueban **en cada paso** de todas las pruebas, no solo en una:
   - I1: `Fresh` solo en `Tracking` con medida y edad 0.
   - I2: en `Unstable` y `Lost` el vector no cambia salvo edad y `stale`.
   - I3: sin valor previo, vector ausente (no cero).
   - I4: un `Held` conserva sus arcsec; solo un cambio de referencia o calibración los sustituye, mediante `rebind` con el desvío que recalcula el llamante.
   - I5: con la señal activa, nunca `Fresh`; el `Held` pasa a `stale` solo si hay edad máxima configurada y se supera.
   - I6: nada de NaN ni infinito en lo publicado.
4. **Señal de montura (D9).** Señal no configurada → inactiva. Corte del enlace (§6.2, fila 21): hasta `mount_link_timeout` se conserva el último valor y no cambia el estado; más allá, se trata como inactiva con `mount_link_lost` = `true`, sin pasar a `Unstable` por el corte (el temporizador se prueba en `mount_signal`, con reloj inyectado). Señal activa en cada estado (filas 4, 8, 19). Prioridad sobre el salto, el emborronamiento y el cambio global en el mismo fotograma. Al desactivarse: en `Unstable`, holdoff y luego `S` estables; en `Searching` y `Lost`, los contadores reanudan desde 0 (fila 19).
5. **Inestabilidad (D7).** Con imagen: tras `unstable_timeout_frames`, `Lost` con causa `UnstableTimeout`. Con señal activa: el reloj **no** avanza y el estado no pasa a `Lost`; el `Held` se conserva y es `stale` solo si hay edad máxima configurada y se supera.
6. **Huecos y descartados.** `index` con saltos: los contadores no cambian, `dropped` suma y el salto no se juzga si el hueco supera G. `age_frames` crece por el salto.
7. **Reinicios (D11).** Una serie nueva, un cambio de modo o de geometría: `Searching`, contadores a 0, vector descartado, `resets` + 1. Un cambio de referencia o de valores de calibración: sin reinicio; el llamante recalcula el desvío desde el centroide y la máquina lo reemplaza con `rebind` (sin `Held`, `rebind` no hace nada; frescura, edad e índice de origen no cambian). Un fotograma con `series_inconsistent`: fallo con causa `SeriesInconsistent`, sin volver a enlazar.
8. **Calibración (§8 filas 14 a 18).** `Missing`, `Mismatch`, `MismatchAccepted`, `ReferenceUnusable` y sin elevación: el estado de seguimiento **no cambia**. Con `ReferenceUnusable`, la aplicación **arranca**, publica solo píxeles respecto a `frame_center` con el error de configuración y el nombre de la referencia visibles, y no cambia de referencia en silencio. **Salto sin escala:** con la calibración `Missing` y `jump_threshold_px` configurado, se usa el umbral en píxeles (`PixelThreshold`); sin escala ni umbral en píxeles, el salto queda desactivado y la salida lleva `jump_check = Disabled` con un aviso en **cada** resultado mientras dure, nunca en silencio.
9. **Sesión.** `EndOfSource` y `request_stop()`: `Finished`, estado conservado, pasos posteriores sin efecto. `Fatal`: `Failed`. Ninguno pasa a `Lost`.
10. **Inyección de fallos, sin excepciones ni cierres [Decidido].** Cada evento (`Corrupt`, `Timeout`, `EndOfSource`, `Fatal`, señal que se activa y desactiva, calibración `Missing`/`Mismatch`/`ReferenceUnusable`, elevación `NaN` (la candidata trae un `SkyOffset` sin `dAz`, con `DazReason`), centroide `NaN`, lista de detecciones vacía, imagen toda negra o saturada, cambio de tamaño a mitad de serie, PNG truncado real en `tests/data/`) se inyecta en cada estado. El test envuelve la llamada en `try/catch` y **falla si escapa cualquier excepción**.
11. **Prueba aleatoria con semilla.** Secuencias de eventos al azar (semilla fija, registrada). En cada paso se comprueba: no escapa ninguna excepción; solo ocurren transiciones de la tabla de §8; se cumplen I1 a I6; los contadores nunca son negativos. Se ejecutan al menos 10⁶ pasos y la memoria no crece (las trayectorias guardan coordenadas, no fotogramas, `fuente_fotogramas.md` §5).
12. **Determinismo.** La misma secuencia de entradas da la misma secuencia de salidas, dos veces seguidas.
13. **Datos reales con el blanco perdido a propósito.** Sobre series de calibración (`tests/data/`), se borra el objetivo (se pinta fondo sobre la estrella) a partir del fotograma k. Se espera `Lost` en k + N. Se ejecuta con la CLI en ucrt64 y clang64: código de salida 0, cero excepciones, sin cierre. Medida de la latencia de transición y de las transiciones falsas, anotada en `docs/experimentos/` **[Decidido]** (valores iniciales de §4.5 a validar).
14. **`Realtime` con procesado lento.** Con reloj inyectado que avanza varios periodos entre lecturas: los descartados no cuentan como fallos y `age_frames` crece.
15. **Vector retenido sin caducidad (requisito (ROA, 05/12)).** Con la edad máxima desactivada (por defecto), tras pasar a `Lost` y muchos pasos más el `vector` sigue presente, `Held` y sin `stale`; con `stale_after_s` configurado, pasa a `stale` al superarlo. `Lost` no borra el vector.
16. **Maniobras reales.** Cuando lleguen los vídeos de pasadas (§3 del contexto), se miden la velocidad y la duración de las maniobras para fijar J, S y el timeout.

Los tests 1 a 9, 11, 12 y 15 no necesitan ni imágenes ni SuperNOVAS. Si el toolchain lo admite, la prueba aleatoria se repite con los sanitizers (SUPUESTO: no verificado en MinGW).

---

## 14. Decisiones tomadas y alternativas descartadas

Pensado para la memoria de I+D. Juan tomó las decisiones el 2026-12-03. Las respuestas del ROA del 2026-12-05 cambian D7 a D10 y añaden las filas finales; lo que viene de ellas se marca «requisito (ROA, 05/12)».

| # | Decisión | Alternativas descartadas y motivo | Etiqueta |
|---|---|---|---|
| D1 | Cuatro estados de seguimiento: `Searching`, `Tracking`, `Unstable`, `Lost` (§3.1) | *Estados extra* («sin calibración», «pausa montura», «fin de fuente»): multiplican las combinaciones y mezclan lo que se sigue con lo que se puede publicar | [Decidido] |
| D2 | Calibración, fuente y señal de montura como campos **ortogonales**, no estados | *Un estado por motivo*: `Missing`, `Mismatch` y la falta de elevación solo cambian qué campos hay | [Decidido] |
| D3 | Ciclo de vida de la sesión aparte: `Running` / `Finished` / `Failed`. `EndOfSource` no es `Lost` | *Pasar a `Lost` al acabar*: no es pérdida de blanco | [Decidido] |
| D4 | Confirmar con `M` detecciones **consecutivas y coherentes** (§4.1) | *M de K*: queda como parámetro opcional por si el satélite débil lo necesita | [Decidido] |
| D5 | Perder con `N` fallos consecutivos sin medida válida. `Corrupt` y `Timeout` cuentan; los descartados y los fotogramas de maniobra no (§4.2) | *Solo «sin detección»*: un fotograma ilegible tampoco da una medida. *Contar los descartados*: no se leyeron | [Decidido] |
| D6 | Entrar en `Unstable` a la primera marca; salir con `S` fotogramas estables con detección. Salto en arcsec | *Histéresis de entrada*: arriesgaría usar un fotograma de maniobra en el vector. *Salto en píxeles*: las escalas difieren ×25 | [Decidido] |
| D7 | `Unstable` tiene tiempo máximo (`unstable_timeout_frames`), con el reloj **detenido mientras la señal está activa**. Al agotarse, `Lost` con `UnstableTimeout`. El `Held` se conserva; `stale` solo con edad máxima configurada (D8) | *Sin límite*: un emborronamiento persistente dejaría el estado atascado. *Límite que corre siempre*: una maniobra larga del operador acabaría en `Lost` sin que el blanco se haya perdido | [Decidido]; que el enlace perdido ya no detenga el reloj, requisito (ROA, 05/12), ver D9 |
| D8 | Valor congelado siempre, con edad. `stale` solo si hay edad máxima configurada (`stale_after_s`), **desactivada por defecto** | *Retirarlo al caducar*: §5 pide «último valor congelado» y el ROA mantiene la posición aunque no se encuentre (05/12). *Caducar a los 5 s por defecto*: era SUPUESTO y contradice esa respuesta | [Decidido] el valor congelado siempre; edad máxima configurable y desactivada por defecto: requisito (ROA, 05/12) |
| D9 | La señal de montura tiene prioridad absoluta: activa, fuerza `Unstable` **[Decidido]**. No configurada → inactiva **[Decidido]**. Un corte del enlace conserva el último valor y se sigue procesando (requisito (ROA, 05/12)); si dura más de `mount_link_timeout` (1 s por defecto, **[Propuesta]**), se trata como inactiva y el resultado lo marca (`mount_link_lost`) | *Estado «pausa» propio*: un estado más sin necesidad. *Solo una bandera*: no impediría usar el vector. *Enlace perdido = montura activa* (propuesta anterior, SUPUESTO): los cortes serán de microsegundos y el algoritmo debe seguir (ROA, 05/12) | [Decidido] la prioridad y «no configurada → inactiva»; requisito (ROA, 05/12) conservar el valor y seguir; [Propuesta] `mount_link_timeout` y la marca |
| D10 | Un solo `vector` con `freshness` (`Fresh` / `Held`), edad y `stale` (solo con edad máxima configurada: el `Held` no caduca por defecto, requisito (ROA, 05/12)). Los invariantes I1–I6 son pruebas obligatorias | *Dos bloques* (`current` y `held`): invita a leer `held` como actual. *Vector solo con medida actual*: `Unstable` y `Tracking` con fallos quedarían sin valor que mostrar | [Decidido] |
| D11 | Reinicio a `Searching` solo cuando cambian los píxeles comparables (serie, geometría, modo, operador). Un cambio de referencia o de calibración no reinicia: el llamante recalcula el desvío y la máquina lo reemplaza (`rebind`, §9.2) | *Reiniciar con cualquier cambio*: mover la referencia en la GUI tiraría el seguimiento. *Nada reinicia*: un volteo o un recorte nuevos invalidarían el vector retenido | [Decidido] que cambiar referencia o calibración no reinicie; [Propuesta] el mecanismo (`rebind` con el desvío que recalcula el llamante) |
| D12 | Los descartados en `Realtime` son neutros. El salto solo se juzga si el hueco ≤ G | *Contarlos como fallos*: no se leyeron. *Escalar el umbral por el tiempo*: depende de una hora con incertidumbre | [Decidido] |
| D13 | Una máquina, parámetros por modo. Modos excluyentes en el objetivo principal; el haz es detección secundaria en satélite | *Tres máquinas*: duplicaría la lógica | [Decidido] |
| D14 | `ReferenceUnusable` **no impide arrancar**: se trata como `Missing`, solo píxeles respecto a `frame_center`, indicando la referencia pedida y el error de configuración. Nunca se cambia de referencia en silencio | *Impedir arrancar*: cerraría la aplicación por una errata de configuración (§5 del contexto) | [Decidido] |
| D15 | La elección del objetivo queda fuera. La máquina recibe «detección candidata o ninguna» | *La máquina elige*: mezcla identificación y seguimiento | [Decidido] (issues 8, 14 y 9) |
| D16 | Valores iniciales de §4.5 como SUPUESTO configurables, a validar en el registro de experimentos | *Dejarlos sin valor*: no se podría probar | [Decidido] |
| D17 | Función de transición pura, sin reloj ni hilos (§2) | *Máquina con reloj y hilos propios*: no se prueba con secuencias deterministas | [Decidido] |
| D18 | Un `Ok` sin candidata con emborronamiento o cambio global es un fotograma de maniobra (fila 3b): pasa a `Unstable` como la fila 2, sin fallo. Coherente con D5 (los fotogramas de maniobra no cuentan como fallo) y con D6 (se entra en `Unstable` a la primera marca). D7 evita que se quede atascado: el reloj de inestabilidad lleva a `Lost` con `UnstableTimeout` | *Contarlo como fallo (fila 3 única)*: una maniobra larga sin candidata acabaría en `Lost` con `TargetNotFound`, sin que el blanco se haya perdido, y contradice D5 y D6 | [Decidido, 02/01/2027] |
| — | Filas 6 a 8 de §8 (`Corrupt` y `Timeout`: fallo en `Tracking`, neutros en `Searching` y `Lost`); `Timeout` suma 1 al reloj de inestabilidad (el valor es SUPUESTO) | *Contarlos siempre como neutros*: un fotograma sin medida no confirma que el objetivo siga | [Decidido] (2026-12-03) |
| — | Sin escala utilizable: `jump_threshold_px` y `confirm_radius_px` opcionales por cámara (5″ ≈ 66 px SFEL, ≈ 2,6 px RASA en el ejemplo); sin escala ni umbral en píxeles, el salto queda desactivado **con aviso visible** | *Valor por defecto en píxeles*: no hay uno válido para las dos cámaras. *Desactivar sin avisar*: un criterio que falta sin decirlo es peor que uno que avisa | [Decidido] (2026-12-03) |
| — | Holdoff tras la señal; `stale_after_frames`; causas de `Unstable` y `Lost`, salvo `SeriesInconsistent` como causa de `Lost`, que sigue como [Propuesta] | — | [Decidido] (2026-12-03) |
| — | M de K opcional, desactivado por defecto; seguir detectando con la señal activa si el presupuesto lo permite, sin cambiar estado ni vector; derivar el tiempo del índice y el periodo solo con hora `Unknown` | *M de K activo por defecto*: más complejo sin necesidad probada. *Parar la detección con la señal activa*: se pierde el candidato para el overlay. *Derivar siempre el tiempo*: ignora la hora que da la fuente | [Decidido] (2026-12-03) |
| — | Forma exacta de los campos de §2 (la fija la issue 2), interfaz C++ de §11 (revisión de Ramón y Mireya) y candidato «sin usar» en el overlay (issue 9) | — | [Propuesta] |
| — | Entrada futura opcional `laser_firing`, análoga a la señal de montura y solo informativa (§6.4) | *Usarla para cambiar el estado*: el haz no tiene un tiempo normal sin verse (ROA, 05/12) | Sugerencia del ROA (05/12); nombre, valor por defecto y carácter informativo: [Propuesta] |
| — | Haz sin límite de tiempo: se publica si se ve o no; en modo haz no se declara `Lost` por no verlo (§7.5) | *`N` fijo para el haz*: el ROA no fija un tiempo normal sin ver el haz | Requisito (ROA, 05/12); aplicación a `lose_frames`: [Propuesta] |
| — | Un resultado por fotograma, siempre con su estado (§15, pregunta 1) | *Publicar solo los cambios de estado* | Requisito (ROA, 13/12/2026) |

---

## 15. Preguntas abiertas

### Para el ROA (Discord)

Ninguna abierta.

### Respondidas por el ROA (13/12/2026, Jesús Relinque)

No son preguntas abiertas; se dejan aquí para trazabilidad.

1. **Estado en cada fotograma** (reformulada: el ROA no entendió la anterior el 05/12). Nuestro resultado lleva siempre el estado del seguimiento (`Searching`, `Tracking`, `Unstable` o `Lost`). ¿Su bucle necesita recibir ese estado con **cada** resultado, o le basta con que se le avise **cuando cambia**? **Respondida (ROA, 13/12/2026): el bucle recibe el estado de forma continua, haya o no cambios.** Aplicado: se publica un resultado por fotograma, con su estado (§14).

### Respondidas por el ROA (05/12/2026, Jesús Relinque y Ángel Vera)

No son preguntas abiertas; se dejan aquí para trazabilidad.

- **Vector retenido o caducado** → una vez detectado el satélite, la posición se mantiene aunque no se encuentre. Aplicado: el `Held` no caduca por defecto y la edad máxima es configurable (§7.1, D8); `Lost` se sigue declarando tras N fallos sin borrar el vector (§4.4). Para basura espacial, el ROA admite el mismo criterio o uno configurable.
- **Señal de montura** → la definición la propone el equipo (issue 5); los cortes del enlace serán de microsegundos y el algoritmo debe seguir. Aplicado: §6.2 y D9.
- **Tiempo sin ver el haz** → no hay un tiempo normal: sin límite de tiempo, se publica si se ve o no. Aplicado: §7.5 y §6.4.

### Internas (las resolvemos nosotros)

- **Pendiente:**
  - Validar los valores iniciales de §4.5 (M, N, J, S, holdoff, timeout, `mount_link_timeout`) con datos reales y anotarlo en `docs/experimentos/`.
  - Medir la velocidad residual y la duración de las maniobras con los vídeos de pasadas (§3 del contexto), para fijar J, S y el timeout.
  - Si en directo un `Timeout` equivale a un periodo para el reloj de §4.3 (el criterio es [Decidido]; el valor, SUPUESTO).
  - Comprobar si los sanitizers funcionan en los toolchains del Dev Drive (§13).
  - Validar con el ROA, cuando exista la señal, qué hacer si un corte del enlace supera `mount_link_timeout` con el último valor `Active` (hoy se trata como desactivación, §6.2, **[Propuesta]**).
- **Fuera de este documento:**
  - El formato de la salida (campos, nombres, JSON) y cómo se muestra el estado al operador: issues 2 y 9.
  - La señal de montura (formato, simulación y activación a mano): issue 5; la definición la propone el equipo (ROA, 05/12).
  - La elección del objetivo y los detectores: issues 8, 14 y 9.
  - El cambio de modo (estrellas, satélite, haz) como evento de la aplicación: issue 6 (arquitectura).
