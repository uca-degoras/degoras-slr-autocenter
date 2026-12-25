# Diseño de la interfaz gráfica Qt (`apps/gui`)

**Estado:** borrador para revisión (14/12/2026)  
**Autor del diseño:** Daniel  
**Revisores:** Mireya y Juan  

**Issue:** «Diseño de la interfaz: bocetos de los tres modos y overlay» (issue 9 de `docs/plan-issues.md`; #22 en GitHub), milestone *Fase 1 - Contratos*.  

**Requisitos que cubre:** `docs/contexto_proyecto.md` §4 (overlay de referencia del ROA), §5 (aplicación de escritorio Qt simple, una sola aplicación con tres modos, salida como etiquetas y overlay, pérdida de blanco sin excepciones ni cierres) y §8.8 (`gui`).  

**Depende de:**
- `docs/diseno/contrato_salida.md` (issue 2 de `docs/plan-issues.md`; #15 en GitHub, aprobado): estructura `result::FrameResult`, `VectorOutput`, `ReferenceOutput`, `LaserBeamOutput`, `StarDetection` y `TargetMetrics`.

- `docs/diseno/calibracion.md` (issue 3 de `docs/plan-issues.md`; #16 en GitHub): estados de calibración (`CalibrationState`), motivos de ausencia de `dAz` (`DazReason`) y transparencia sobre la fiabilidad y origen de la referencia (`ParamStatus`, `ReferenceOrigin`, §4.3).

- `docs/diseno/estados.md` (issue 4 de `docs/plan-issues.md`; #17 en GitHub, aprobado): estados (`Searching`, `Tracking`, `Unstable`, `Lost`), frescura (`Fresh`, `Held`), causas de inestabilidad/pérdida, señal de montura (`mount_signal`, `mount_link_lost`), criterio de salto (`jump_check`) y contador de descartados (`counters.dropped`).

- `docs/diseno/arquitectura.md` (issue 6 de `docs/plan-issues.md`; #19 en GitHub): Qt aislado exclusivamente en `apps/gui`, tipos de `tracking` declarados en `result` (D7), recepción de `FrameOutput` mediante ranura *latest-wins* sin bloquear el hilo de procesado, cola de órdenes hacia `core` (§6.2) y atribución del catálogo IAU-CSN (§8).

- `docs/diseno/senales_externas.md` (issue 5 de `docs/plan-issues.md`; #69 en GitHub, aprobado): control manual de simulación de movimiento de montura (`ManualMount` / `ManualControl::set_active()`, §3.5 y §6) y estados de disparo láser.

## Cómo leer este documento

Cada decisión lleva una etiqueta según `docs/diseno/README.md`:
- **[Decidido]**: Decidido de forma explícita en el diseño del proyecto o en los contratos previos; cuando viene de otro contrato, se cita dónde («[Decidido] en `contrato_x.md` §X»).

- **[Propuesta]**: Diseño propuesto para la interfaz gráfica (disposición de paneles, paleta de estados y esqueleto inicial), pendiente de revisión por el equipo.

- **SUPUESTO**: Parámetro o detalle pendiente de confirmar con el ROA o validar con datos reales.

- **Requisito (ROA, fecha)**: Pedido o confirmado directamente por el ROA; se respeta y no se discute aquí.

## 1. Principios de diseño y arquitectura de la GUI

1. **Qt aislado en `apps/gui` ([Decidido], `contexto_proyecto.md` §5 y §8.8; `arquitectura.md` D4):** Ninguna librería de `libs/*` ni `apps/cli` incluye cabeceras de Qt ni enlaza `Qt6::*`. Toda la interfaz se construye con **Qt 6 Widgets** (`QMainWindow`, `QWidget`, `QPainter`, `QLabel`, etc.).
2. **Una sola ventana con tres modos ([Decidido], `contexto_proyecto.md` §5; `estados.md` D13):** La interfaz comparte la misma estructura visual para los tres modos excluyentes (`Stars`, `Satellite`, `Beam`), adaptando únicamente los controles específicos del modo y las capas visibles del *overlay*.
3. **Sin bloqueo ni pérdida de respuesta ([Decidido], `arquitectura.md` D10):** La GUI nunca lee de disco/cámara ni ejecuta procesado. Recibe `core::FrameOutput` (`shared_ptr<const Frame>` + `result::FrameResult`) en una ranura única *latest-wins* protegida por `std::mutex` y repinta en el hilo de Qt. Las acciones del operador sobre la sesión o el procesado (parar, cambiar de modo o fijar una referencia manual) se envían al bucle de procesado mediante una cola de órdenes protegida por `std::mutex` (`arquitectura.md` §6.2).
   - **Control de prueba «Montura en tránsito» ([Propuesta], `senales_externas.md` #69 §3.5 y §6):** A diferencia de las órdenes hacia `core`, este botón/casilla de demostración actúa directamente llamando a `ManualControl::set_active()` sobre el `ManualMount` creado por `make_manual_mount()`, **sin pasar por la cola de órdenes a `core`**.
4. **Visibilidad constante de estados, congelación y avisos ([Propuesta]):** Cuando el objetivo se pierde (`Lost`) o la montura maniobra (`Unstable`), los valores numéricos **no desaparecen ni pasan a cero**: se mantienen visibles con una etiqueta e indicador visual claro de valor congelado (`Held`) y su edad (`age_frames`/`age_s`).

## 2. Bocetos de la interfaz (`wireframes`) para los tres modos **[Propuesta]**

La ventana principal se divide en cuatro zonas fijas:
- **Barra superior (Sesión y Modo):** Selector de fuente (carpeta PNG; vídeo AVI y cámara en vivo `DegorasZwoASI` previstos en `fuente_fotogramas.md` §6), selector de modo (`Estrellas` | `Satélite` | `Haz láser`), selector de punto de referencia (`sensor_center`, `field_stop`, `receiver_axis`, `frame_center`, `manual`), casilla/botón de prueba `[ ] Montura en tránsito` (**[Propuesta]**, `#69`) y controles `Iniciar`/`Detener`/`Reiniciar`/`Acerca de`.
- **Lienzo central (70% del ancho):** Imagen en vivo/serie con zoom/ajuste a ventana y el *overlay* vectorial superpuesto (`QPainter`).
- **Panel lateral derecho (30% del ancho):**
  1. **Estado del seguimiento y sesión** (indicador cromático grande, causas activas, señal de montura —`NotConfigured` por defecto, `Inactive`/`Active` o `Enlace perdido ⚠`— y contador `Descartados (Realtime)`).
  2. **Vector de desvío** (píxeles `dx`, `dy`; centroide; cielo `dAz·cos El`, `dEl`; encoder `dAz`; frescura `Fresh`/`Held` y edad).
  3. **Calibración y métricas** (estado de calibración, referencia activa, FWHM, pico ADU/saturación y estado del haz láser).
- **Barra inferior (Diagnóstico y avisos):** Lista siempre visible de `warnings` activos (ej. `jump_check = Disabled`, `arcsec_unreliable`, `far_from_center`, `Enlace de montura perdido`), estado del enlace de montura (`mount_link_lost`) e información de cámara/fotograma/hora UTC.

### 2.1 Modo Satélite (`Mode::Satellite`) — Seguimiento nominal (`Tracking`)

```text
+-------------------------------------------------------------------------------------------------+
| [Fuente: Serie 28/10 v] [Modo: (*) Satélite ( ) Estrellas ( ) Haz] [Ref: sensor_center v]       |
| [ ] Montura en tránsito [Propuesta #69] [Marcar Ref. Manual] [▶ Iniciar] [■ Detener] [↺]        |
+-----------------------------------------------------------------+-------------------------------+
|                                                                 | ESTADO DEL SEGUIMIENTO        |
|        +El (N)                                                  | [ ● TRACKING (FRESH) ]        |
|           ^        (Círculo naranja: diafragma)                 | Sesión: Running | Input: Ok   |
|           |       .-------.                                     | Montura: NotConfigured        |
|           |     / +-------+ \  <-- Cian: C-SPAD (73" x 73")     | Descartados (Realtime): 0     |
|           |    |  |   +   |  | (Magenta: centro img)            +-------------------------------+
|           |    |  +-------+  |                                  | VECTOR DE DESVÍO              |
|           |     \   *       /                                   | Frescura: FRESH (frame #42)   |
|           |       '-------'  <-- Trayectoria (amarillo)         | dx: -12.40 px | dy: +8.10 px  |
|           +--------> +Az (E)                                    | Centroide: (3111.1, 2095.6)   |
|                                                                 | dAz·cos(El): -23.75"          |
|                                                                 | dEl:         -15.97"          |
| [50" |-----|] (Escala en arcsec)                                | dAz (encoder): -33.59"        |
|                                                                 +-------------------------------+
|                                                                 | CALIBRACIÓN Y MÉTRICAS        |
|                                                                 | Calib: Ready (Provisional)    |
|                                                                 | Ref: sensor_center (3123.5,.) |
|                                                                 | FWHM: 2.2 px (4.25")          |
|                                                                 | Pico: 41120 ADU | Sat: No     |
|                                                                 | Haz láser (sec.): No visto    |
+-----------------------------------------------------------------+-------------------------------+
| Cámara: ASI2600MM | Frame #42 | 2026-12-07T18:30:12.450Z (Measured) | Avisos: Ninguno           |
+-------------------------------------------------------------------------------------------------+
```

**Particularidades en Modo Satélite:**
- El objetivo principal se dibuja con retícula roja en su centroide actual y estela amarilla con las posiciones previas (`trajectory`).

- El haz láser actúa como detección secundaria: si `laser_beam.beam_seen == true`, se dibuja su marca sin alterar el estado del satélite (`estados.md` §10).

- Se muestra un botón auxiliar **«Marcar referencia manual»** por si el operador desea fijar una referencia clicando sobre la imagen (`ReferenceOrigin::Manual`).

### 2.2 Modo Estrellas (`Mode::Stars`) — Búsqueda / Seguimiento con *Plate Solving*

```text
+-------------------------------------------------------------------------------------------------+
| [Fuente: Serie 28/10 v] [Modo: ( ) Satélite (*) Estrellas ( ) Haz] [Ref: sensor_center v]       |
| [ ] Montura en tránsito [Propuesta #69] [Marcar Ref. Manual] [▶ Iniciar] [■ Detener] [↺]        |
+-----------------------------------------------------------------+-------------------------------+
|                                                                 | ESTADO DEL SEGUIMIENTO        |
|     (o) Estrella campo (verde)                                  | [ ● TRACKING (FRESH) ]        |
|                                                                 | Plate Solving: Resuelto (WCS) |
|         +El                                                     | Montura: Inactive (Enlace OK) |
|          ^         (o) Estrella campo (verde)                   | Descartados (Realtime): 2     |
|          |                                                      +-------------------------------+
|          |            [+] <-- Estrella principal (ROJO)         | VECTOR DE DESVÍO              |
|          |                    (identificada por WCS)            | Frescura: FRESH (frame #18)   |
|          +---> +Az                                              | dx: +3.20 px | dy: -1.85 px   |
|                                                                 | Centroide: (3126.7, 2085.6)   |
|     (o) Estrella campo (verde)                                  | dAz·cos(El): +6.18"           |
|                                                                 | dEl:         +3.58"           |
| [50" |-----|]                                                   | dAz (encoder): +8.74"         |
|                                                                 +-------------------------------+
|                                                                 | CALIBRACIÓN Y MÉTRICAS        |
|                                                                 | Estrellas detectadas: 14      |
|                                                                 | Seeing (FWHM): 2.70"          |
|                                                                 | Pico: 38900 ADU | Sat: No     |
|                                                                 | Haz láser (sec.): Visto (x,y) |
+-----------------------------------------------------------------+-------------------------------+
| Cámara: ASI2600MM | Frame #18 | 2026-12-07T18:31:04.120Z (Measured) | Avisos: Ninguno           |
+-------------------------------------------------------------------------------------------------+
```

**Particularidades en Modo Estrellas:**
- Pinta todas las estrellas secundarias de campo (`result.stars`) con círculos/cruces **verdes** y destaca únicamente la estrella principal identificada tras *plate solving* en **rojo** (`contexto_proyecto.md` §4).

- Muestra el estado de resolución astrométrica y el número total de estrellas detectadas en el campo.

### 2.3 Modo Haz Láser (`Mode::Beam`) — Detección intermitente del haz

```text
+-------------------------------------------------------------------------------------------------+
| [Fuente: Cámara Live v] [Modo: ( ) Satélite ( ) Estrellas (*) Haz] [Ref: receiver_axis v]       |
| [ ] Montura en tránsito [Propuesta #69] [Marcar Ref. Manual] [▶ Iniciar] [■ Detener] [↺]        |
+-----------------------------------------------------------------+-------------------------------+
|                                                                 | ESTADO DEL SEGUIMIENTO        |
|         +El                   (CONGELADO)                       | [ ⏸ TRACKING (HELD - 4 fr) ]  |
|          ^        +-------+                                     | Haz en este frame: NO VISTO   |
|          |        |   +   | <-- Centro receptor (magenta)       | Montura: NotConfigured        |
|          |        |  (x)-->* <-- Punta congelada -> Apuntado    | Descartados (Realtime): 0     |
|          |        +-------+     (origen: frame #105)            +-------------------------------+
|          |                                                      | VECTOR DE DESVÍO              |
|          +---> +Az                                              | Frescura: HELD (hace 4 fr/1.1s)|
|                                                                 | dx: +1.10 px | dy: +0.50 px   |
|                                                                 | Punta haz: (1921.1, 1080.5)   |
| [10" |-----|]                                                   | dAz·cos(El): +0.08"           |
|                                                                 | dEl:         -0.04"           |
|                                                                 | dAz (encoder): +0.11"         |
+-----------------------------------------------------------------+-------------------------------+
| Cámara: ASI585MC | Frame #109 | 2026-12-07T18:35:00.800Z (Measured) | Avisos: Haz intermitente  |
+-------------------------------------------------------------------------------------------------+
```

**Particularidades en Modo Haz Láser:**
- Según `estados.md` §7.5 (requisito ROA 05/12), el haz no siempre se ve y **no pasa a `Lost` por dejar de verse** (`lose_frames` sin límite). La interfaz destaca si el haz está presente en el fotograma actual (`laser_beam.beam_seen`) y mantiene congelada (`Held`) la última punta válida cuando el pulso no aparece.

- **Overlay específico del haz láser (Requisito ROA, 16/12):** el overlay dibuja la **punta del cono** del haz láser, el **punto de apuntado** (posición del objeto + offset configurable en Az/El, por defecto `0, 0`) y una **flecha de corrección** desde la punta hasta el punto de apuntado.

- Muestra el estado de la señal informativa `laser_firing`: el tipo `LaserFiringStatus` está aprobado (**[Decidido]** en `contrato_salida.md`), mientras que los valores concretos `NotConfigured`, `Inactive` y `Active` permanecen en **`[Propuesta]`** hasta cerrar la issue 5 (`estados.md` §6.4 y `senales_externas.md`).

## 3. Especificación del *Overlay* de referencia del ROA (`contexto_proyecto.md` §4)

Todos los elementos gráficos se dibujan en coordenadas de píxel del fotograma escaladas proporcionalmente al tamaño del widget en pantalla (manteniendo la relación de aspecto).

| Elemento del overlay | Etiqueta | Color exacto (`contexto_proyecto.md` §4) | Código RGB / Hex **[Propuesta]** | Geometría y comportamiento visual |
|---|---|---|---|---|
| **Estrella / objetivo principal** | **Requisito (ROA)** (`contexto_proyecto.md` §4) | **Rojo** | `#FF2A2A` (`Qt::red`) | **[Propuesta]** Cruz + círculo centrado en `(vector.centroid_x_px, vector.centroid_y_px)`. Si `freshness == Held`, se dibuja con trazo discontinuo para indicar posición congelada. |
| **Haz láser (punta, punto de apuntado y flecha)** | **Requisito (ROA, 16/12)** | **Rojo** (punta) y **Amarillo** (apuntado y flecha) | `#FF2A2A` / `#FFD600` | **[Propuesta]** Retícula en la **punta del cono** (`tip_x_px`, `tip_y_px`; discontinua si `Held`), marca en el **punto de apuntado** (`aim_x_px`, `aim_y_px`) y **flecha de corrección** desde la punta hasta el punto de apuntado. |
| **Otras estrellas de campo** | **Requisito (ROA)** (`contexto_proyecto.md` §4) | **Verde** | `#00E676` (`Qt::green`) | **[Propuesta]** Círculos pequeños en cada entrada `(x_px, y_px)` de `result.stars` (activo principalmente en modo `Stars`). |
| **Trayectoria del objetivo** | **Requisito (ROA)** (`contexto_proyecto.md` §4) | **Amarillo** | `#FFD600` (`Qt::yellow`) | **[Propuesta]** Polilínea que une las coordenadas `(centroid_x_px, centroid_y_px)` de los fotogramas válidos acumulados en la sesión (solo coordenadas en memoria, nunca copias de imagen; `arquitectura.md` §6.2). |
| **Centro de imagen / referencia** | **Requisito (ROA)** (`contexto_proyecto.md` §4) | **Magenta** | `#FF00FF` (`Qt::magenta`) | **[Propuesta]** Cruz fina en el centro geométrico del fotograma y marca de la referencia activa `(reference.x_px, reference.y_px)`. |
| **Diafragma de campo (`field_stop`)** | **Requisito (ROA)** (`contexto_proyecto.md` §4) | **Naranja** | `#FF9100` | **[Propuesta]** Circunferencia centrada en el diafragma con su radio en píxeles (ver §5.1 cuando la referencia activa no es `field_stop`). |
| **Campo del C-SPAD** | **Requisito (ROA, 16/12)** (`contexto_proyecto.md` §4) | **Cian** | `#00E5FF` (`Qt::cyan`) | **[Propuesta]** **Recuadro de `73″ × 73″`** del campo efectivo del detector C-SPAD, centrado por defecto en el eje del receptor con **offset configurable en acimut y elevación** (su centro llega ya calculado desde calibración en `SessionCalibrationSummary`; ver §5.1). |
| **Ejes `+Az` y `+El`** | **Requisito (ROA)** (`contexto_proyecto.md` §4) | **Blanco / Cian claro** con etiquetas | `#FFFFFF` | **[Propuesta]** Dos flechas ortogonales en una esquina del lienzo rotadas según el ángulo `roll_deg` de la sesión (`-0.76°` en RASA-8, `+1.0°` en SFEL-RX600; `+El` hacia arriba, `+Az` hacia la derecha; ver §5.1). |
| **Escala en arcosegundos** | **Requisito (ROA)** (`contexto_proyecto.md` §4) | **Blanco** con fondo semitransparente | `#FFFFFF` sobre `rgba(0,0,0,160)` | **[Propuesta]** Barra gráfica graduada en la esquina inferior izquierda cuya longitud en píxeles corresponde a un valor redondo en arcsec (ej. `50"` en RASA, `10"` en SFEL), calculada a partir de la escala en `"/px` (ver §5.1). Oculta con aviso si no hay escala utilizable. |
| **Texto resumen en imagen** | **Requisito (ROA)** (`contexto_proyecto.md` §4) | **Blanco / Amarillo** | `#FFFFFF` / `#FFD600` | **[Propuesta]** Bloque compacto en esquina superior izquierda con centroide o punta del haz `(x, y)` en px y desvío `(dx, dy)` en px y `(dAz·cos El, dEl, dAz)` en arcsec. |
| **Candidato descartado («sin usar»)** | **[Propuesta]** | **Gris / Ámbar tenue** | `#9E9E9E` (discontinuo) | Si en `Unstable` o con `MountSignal::Active` existe una detección candidata no incorporada al `vector` (`estados.md` §7.2), se pinta como cruz discontinua gris para diagnóstico sin confundirla con el objetivo confirmado. |

## 4. Visualización de estados, fotogramas descartados y casos límite **[Propuesta]**

### 4.1 Estados de seguimiento (`tracking::TrackState`)

El panel superior derecho muestra un distintivo de estado de alto contraste acompañado de su subestado (`freshness` y causas):

| Estado (`track_state`) | Color del distintivo | Texto mostrado al operador | Comportamiento de las etiquetas numéricas |
|---|---|---|---|
| **`Searching`** | Azul (`#1976D2`) | `BUSCANDO OBJETIVO` (`confirm_count / M`) | Etiquetas de desvío muestran `--` (`vector == null`, `estados.md` §7.3). |
| **`Tracking`** (con `Fresh`) | Verde (`#2E7D32`) | `SIGUIENDO (ACTIVO)` | Muestra valores actuales en blanco/verde brillante (`age_frames = 0`). |
| **`Tracking`** (1 a N-1 fallos, `Held`) | Verde con borde ámbar | `SIGUIENDO (RETENIDO miss k/N)` | Mantiene el último desvío en ámbar indicando `Congelado (hace X frames)`. |
| **`Unstable`** | Ámbar / Naranja (`#EF6C00`) | `INESTABLE` + causas (`MountSignal`, `Jump`, `Blur`, `GlobalChange`, `Settling`) | Mantiene congelado el último vector (`Held`) con su edad; no actualiza con el fotograma inestable. |
| **`Lost`** | Rojo (`#C62828`) | `PERDIDO` + causa (`TargetNotFound`, `NoImage`, `SeriesInconsistent`, `UnstableTimeout`) | **Nunca borra los números ni cierra la ventana** (`contexto_proyecto.md` §5): muestra el último vector congelado (`Held`) con su edad (`age_frames` y `age_s`). |

### 4.2 Contador de fotogramas descartados, señal de montura y casos límite

- **Fotogramas descartados (`counters.dropped`):** Se muestra siempre visible en el bloque de estado bajo la etiqueta única **`Descartados (Realtime): N`** (`estados.md` §5.2 y `contrato_salida.md` §2). En modo `Fast` permanece en `0`; en modo `Realtime` sube cuando `PacedSource` salta fotogramas para mantener la cadencia, resaltándose en ámbar si aumenta de forma sostenida.
- **Estado de sesión (`session_state`):** Etiqueta dedicada (`Running`, `Finished`, `Failed`). Al llegar a `Finished` o `Failed` conserva en pantalla el último fotograma y el último `FrameResult` sin cerrar la aplicación.
- **Señal de montura y pérdida de enlace (`mount_signal` y `mount_link_lost`, `estados.md` §6 y §6.2):**
  - **`NotConfigured`:** Valor por defecto mostrado mientras no haya señal configurada (`Montura: NotConfigured`).
  - **`Inactive` / `Active`:** Cuando hay señal configurada y enlace operativo, muestra `Montura: Inactive (Enlace OK)` o `Montura: Active (En tránsito)` en ámbar (forzando estado `Unstable`).
  - **`mount_link_lost == true`:** Si se pierde la comunicación con la montura más allá del *timeout*, el panel derecho destaca **`Montura: Enlace perdido ⚠`** en rojo/ámbar y la barra inferior muestra de forma permanente el aviso **`Enlace de montura perdido`**.
- **Casos degradados de calibración o elevación (`contrato_salida.md` §4):**
  - Si `dAz_arcsec` es `null`, la etiqueta `dAz (encoder)` muestra `N/D` junto al motivo legible de `daz_reason` (`Sin elevación`, `Cerca del cénit`, `Sin calibración`).
  - Si `arcsec_unreliable == true` (`MismatchAccepted`), los valores en arcsec llevan el icono `⚠` y color ámbar.
  - Si `far_from_center == true`, se resalta un aviso de pérdida de precisión lineal.
  - Si `reference.status == Assumed` (ej. `receiver_axis` centrado por supuesto del ROA; `calibracion.md` §4.1 y §4.3) o `reference.origin == Json` (valor inicial de `field_stop` sin medida de sesión), la etiqueta de referencia lo indica explícitamente (`(Supuesto)` / `(Inicial JSON)`).

## 5. Campos de `result::FrameResult` (#15) y datos geométricos de sesión

La GUI **no lee directamente** ficheros JSON ni estructuras internas de `core` o `calibration`: consume `core::FrameOutput` (`frame` + `result::FrameResult` definido en `docs/diseno/contrato_salida.md` §2):

| Bloque en `FrameResult` | Campos utilizados por `apps/gui` | Para qué los usa la interfaz |
|---|---|---|
| **Identificación y tiempo** | `camera_id`, `mode`, `frame_index`, `timestamp_utc`, `time_quality` | Cabecera/barra inferior (identificación de cámara activa; los parámetros geométricos de calibración no se deducen en la GUI a partir de `camera_id`, ver §5.1). |
| **Estados y señales** | `session_state`, `input_status`, `track_state`, `unstable_causes`, `lost_cause`, `mount_signal`, `mount_link_lost`, `laser_firing` | Distintivo principal de estado, señal de montura (`NotConfigured` por defecto, `Inactive`/`Active`, o alerta si `mount_link_lost == true`) y estado del disparo láser. |
| **Contadores** | `counters.confirm_count`, `counters.miss_count`, `counters.dropped` | Progreso de confirmación/pérdida y contador obligatorio **`Descartados (Realtime)`**. |
| **Calibración y referencia** | `calibration_state`, `calibration_provisional`, `reference.name`, `reference.requested_name`, `reference.status`, `reference.origin`, `reference.x_px`, `reference.y_px`, `reference.radius_px` | Dibujo de la referencia activa (magenta), círculo del diafragma `field_stop` cuando es la referencia activa, etiquetas de origen/fiabilidad (`Assumed`, `Json`) y avisos si `ReferenceUnusable` o `Missing`. |
| **Vector de desvío (`vector`)** | `dx_px`, `dy_px`, `centroid_x_px`, `centroid_y_px`, `dAzCosEl_arcsec`, `dEl_arcsec`, `dAz_arcsec`, `daz_reason`, `arcsec_unreliable`, `freshness`, `source_frame_index`, `age_frames`, `age_s`, `stale`, `far_from_center` | Etiquetas numéricas de desvío, retícula roja del objetivo, historial de trayectoria amarilla e indicador de dato congelado (`Held`). |
| **Detecciones y métricas** | `target_metrics` (`fwhm_px`, `fwhm_arcsec`, `peak_adu`, `saturated`), `laser_beam` (`beam_seen`, `tip_x_px`, `tip_y_px`, `aim_x_px`, `aim_y_px`, `aim_offset_arcsec`, `correction`, `correction_reason` — actualizados al fusionarse la #75 en sustitución de `centroid_x_px`/`centroid_y_px`), `stars` (`x_px`, `y_px`) | Panel de métricas (alerta si `saturated == true`), marca de la punta del haz láser, punto de apuntado y flecha de corrección, y estrellas de campo en verde (`stars`). |
| **Diagnóstico** | `jump_check`, `warnings` | Barra inferior de avisos permanentes (ej. `jump_check == Disabled`, `Enlace de montura perdido`). |

### 5.1 Datos que el *overlay* necesita y `FrameResult` no incluye **[Propuesta]**

`FrameResult` se emite en cada fotograma y **no incluye** cuatro parámetros geométricos necesarios para dibujar el *overlay* completo:

1. La geometría del campo efectivo del **C-SPAD** (**Requisito (ROA, 16/12)**: recuadro cian de `73″ × 73″` con offset configurable en acimut y elevación, incluyendo su centro ya calculado en píxeles desde calibración).

2. La **escala en `"/px`** para dimensionar la barra de escala en arcosegundos.

3. El ángulo de rotación **`roll_deg`** de la cámara para orientar los ejes `+Az` / `+El`.

4. La geometría del diafragma **`field_stop`** (centro y radio en píxeles) cuando la referencia activa seleccionada es otra (p. ej. `sensor_center` o `manual`), ya que `FrameResult::reference.radius_px` solo llega cuando `field_stop` es la referencia activa.

**Origen propuesto (`[Propuesta]`):** La GUI **no debe** fijar valores «por cámara» a partir de `camera_id`, porque duplicaría la calibración que `calibracion.md` centraliza en el fichero JSON de calibración. Se propone que `core` entregue a `apps/gui` un **resumen de calibración de sesión** (`SessionCalibrationSummary`, enviado una sola vez al iniciar o reconfigurar la sesión junto con el estado de calibración) que contenga la escala en `"/px`, `roll_deg`, la geometría de `field_stop` y el campo del C-SPAD (`73″ × 73″` y su centro ya calculado en píxeles con el offset Az/El aplicado), como alternativa limpia a añadir esos campos estáticos en cada `FrameResult`, lo que obligaría a modificar `contrato_salida.md`.

> **Nota de diseño (demo vs. producto):** En el esqueleto de demostración (`OverlayCanvasWidget`), la función auxiliar `arcsecOffsetToImagePx` calcula en la propia GUI el centro del C-SPAD y el punto de apuntado del haz láser. En el producto final, la GUI no debe duplicar esa conversión: el punto de apuntado llega ya calculado en `FrameResult` (`aim_x_px`, `aim_y_px`) y el centro del C-SPAD debe venir ya resuelto desde calibración dentro de `SessionCalibrationSummary`.

*(Nota de licencias, `arquitectura.md` §8: el diálogo «Acerca de» de `apps/gui` incluirá la atribución al WG Star Names de la IAU por el catálogo IAU-CSN y los textos de licencia GPL-3.0-or-later y MPL-2.0).*

## 6. Guía: cómo leer e interpretar la interfaz

Esta sección resume qué significa cada bloque visual en pantalla para un operador o revisor que abra la ventana por primera vez.

### 6.1 Barra superior (Control de sesión y configuración)

| Control | Qué selecciona el operador | Qué ocurre en la aplicación |
|---|---|---|
| **Fuente** | Origen de los fotogramas (`Carpeta PNG`, `Vídeo AVI` o `Cámara ZWO ASI`). | Indica de dónde entran las imágenes. La cámara concreta (`ASI2600MM` / `ASI585MC`) no se elige aquí porque viene identificada en los datos de la propia fuente y se muestra en la barra inferior. |
| **Modo** | Objetivo principal del seguimiento: **Satélite**, **Estrellas** o **Haz láser**. | Cambia qué algoritmo lidera el seguimiento y qué capas se resaltan en el *overlay* (p. ej., estrellas de campo en verde en modo *Estrellas*, o tolerancia infinita a ausencias en modo *Haz láser*). |
| **Referencia** | El punto «cero» respecto al cual se mide el desvío (`sensor_center`, `field_stop`, `receiver_axis`, `frame_center`, `manual`). | Desplaza la cruz **magenta** en el lienzo y recalcula `(dx, dy)` y `(dAz, dEl)` respecto a ese punto. Si el punto elegido no está disponible en la calibración, pasa automáticamente a `frame_center` con aviso. |
| **Marcar Ref. Manual** | Activa la selección por ratón sobre la imagen. | El siguiente clic sobre el lienzo fija las coordenadas de la referencia `manual` para la sesión actual (no modifica los ficheros JSON de calibración). |
| **Montura en tránsito** (**[Propuesta]**, `#69`) | Casilla/botón de simulación para pruebas (`senales_externas.md` §3.5 y §6). | Llama directamente a `ManualControl::set_active()` sobre el `ManualMount` creado por `make_manual_mount()` (**sin pasar por la cola de órdenes hacia `core`**) para simular que la montura está maniobrando. |
| **Iniciar / Detener / Reiniciar** | Control de reproducción y sesión. | **Iniciar** arranca el procesado; **Detener** pausa la sesión manteniendo el último fotograma en pantalla; **Reiniciar** vuelve al inicio de la serie, limpia la trayectoria amarilla y pone los contadores a cero. |
| **Acerca de** | Diálogo informativo y legal. | Muestra versión, créditos del catálogo estelar **IAU-CSN** y textos de las licencias **GPL-3.0-or-later** y **MPL-2.0**. |

### 6.2 Lienzo central (Imagen + *Overlay* vectorial)

Para interpretar los colores superpuestos sobre la imagen de un vistazo:
- **Dónde está el objetivo ahora:** busca la cruz/círculo **rojo** (si el trazo es discontinuo, la posición está congelada de un fotograma anterior). En modo haz láser marca la **punta del cono**, acompañada del **punto de apuntado** y una **flecha amarilla de corrección** entre ambos.
- **Por dónde ha pasado:** sigue la línea **amarilla** (trayectoria acumulada en la sesión).
- **Hacia dónde hay que llevarlo (el «cero»):** busca la cruz **magenta** (punto de referencia activo).
- **Límites ópticos del telescopio receptor:** el círculo **naranja** marca el borde del diafragma (`field_stop`) y el **recuadro cian (`73″ × 73″`, con offset configurable en Az/El)** el campo efectivo del detector **C-SPAD**.
- **Orientación y tamaño real en el cielo:** las flechas **`+Az`/`+El`** (rotadas según `roll_deg`) indican hacia dónde se mueven los ejes de la montura, y la barra inferior izquierda (**`50"`** o **`10"`**) sirve de regla visual en arcosegundos.

### 6.3 Panel lateral derecho (Estado, desvío y calibración)

1. **Bloque superior — Estado del seguimiento:**
   - **Distintivo de color:** **Azul** (`BUSCANDO`) mientras confirma el blanco; **Verde** (`SIGUIENDO`) cuando está enganchado; **Naranja** (`INESTABLE`) si la montura se mueve o la imagen sale borrosa; **Rojo** (`PERDIDO`) si el objetivo desaparece tras `N` fotogramas.
   - **Señal de montura:** Muestra `NotConfigured` por defecto; `Inactive (Enlace OK)` o `Active (En tránsito)` cuando hay señal configurada; o **`Enlace perdido ⚠`** si `mount_link_lost == true`.
   - **Descartados (Realtime):** cuántos fotogramas se ha saltado la fuente porque el procesado iba más lento que la cadencia real (`0` en modo *Fast*).
2. **Bloque central — Vector de desvío:**
   - **Frescura (`FRESH` vs `HELD`):** si pone **`FRESH`**, los números corresponden al fotograma actual. Si pone **`HELD`** (ámbar), el sistema está reteniendo el último dato válido antes de una perturbación o pérdida y muestra cuántos fotogramas/segundos han pasado desde entonces.
   - **Tres formas de leer el desvío:**
     - `dx/dy` (**píxeles**): desplazamiento bruto sobre el sensor respecto a la referencia magenta.
     - `dAz·cos(El)` y `dEl` (**arcsec en el cielo**): separación angular real en la bóveda celeste.
     - `dAz (encoder)` (**arcsec de motor**): giro que debe aplicar el eje de acimut de la montura (aparece como `N/D` si no hay dato de elevación o si se apunta a más de `85°` cerca del cénit).
3. **Bloque inferior — Calibración y métricas:**
   - Muestra si la calibración está lista (`Ready`) o degradada, el nombre y origen de la referencia activa (indicando `(Supuesto)` o `(Inicial JSON)` si no es una medida directa), la nitidez de la imagen (`FWHM`), el pico de brillo (`ADU`, alertando si hay saturación) y si se ve el haz láser secundario.

### 6.4 Barra inferior (Telemetría de fotograma y avisos)

- **Izquierda:** Cámara activa (`ASI2600MM` / `ASI585MC`), número de fotograma (`Frame #N`) y marca temporal UTC junto con su calidad (`Measured`, `Estimated`, etc.).
- **Derecha:** Lista de **avisos activos** (por ejemplo, si el filtro de saltos está desactivado, si la escala es provisional o si se ha perdido el enlace con la montura).

## 7. Compilación de la interfaz gráfica

Los requisitos generales del entorno, dependencias y configuración de CMake del proyecto se documentan en el `README` de compilación del repositorio.

Para compilar únicamente el *target* de la interfaz gráfica (`degoras_gui`), es necesario disponer de **Qt 6 Widgets** (estándar **C++20**). La opción `DEGORAS_BUILD_GUI` está activada por defecto (`ON`):

```bash
cmake -B build
cmake --build build --target degoras_gui
```

Si se compila el resto del proyecto sin la interfaz gráfica (por ejemplo, en un entorno sin Qt 6), se puede desactivar con `-DDEGORAS_BUILD_GUI=OFF`.