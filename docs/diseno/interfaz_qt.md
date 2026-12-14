# Diseño de la interfaz gráfica Qt (`apps/gui`)

**Estado:** borrador para revisión (14/12/2026)  
**Autor del diseño:** Daniel  
**Revisores:** Mireya y Juan  
**Issue:** «Diseño de la interfaz: bocetos de los tres modos y overlay» (issue 9 de `docs/plan-issues.md`; #22 en GitHub), milestone *Fase 1 – Contratos*.  

**Requisitos que cubre:** `docs/contexto_proyecto.md` §4 (overlay de referencia del ROA), §5 (aplicación de escritorio Qt simple, una sola aplicación con tres modos, salida como etiquetas y overlay, pérdida de blanco sin excepciones ni cierres) y §8.8 (`gui`).  

**Depende de:**
- `docs/diseno/contrato_salida.md` (issue 2 de `docs/plan-issues.md`; #15 en GitHub, aprobado): estructura `result::FrameResult`, `VectorOutput`, `ReferenceOutput`, `LaserBeamOutput`, `StarDetection` y `TargetMetrics`.

- `docs/diseno/calibracion.md` (issue 3 de `docs/plan-issues.md`; #16 en GitHub): estados de calibración (`CalibrationState`), motivos de ausencia de `dAz` (`DazReason`) y transparencia sobre la fiabilidad y origen de la referencia (`ParamStatus`, `ReferenceOrigin`, §4.3).

- `docs/diseno/estados.md` (issue 4 de `docs/plan-issues.md`; #17 en GitHub, aprobado): estados (`Searching`, `Tracking`, `Unstable`, `Lost`), frescura (`Fresh`, `Held`), causas de inestabilidad/pérdida, señal de montura (`mount_signal`, `mount_link_lost`), criterio de salto (`jump_check`) y contador de descartados (`counters.dropped`).

- `docs/diseno/arquitectura.md` (issue 6 de `docs/plan-issues.md`; #19 en GitHub): Qt aislado exclusivamente en `apps/gui`, tipos de `tracking` declarados en `result` (D7), recepción de `FrameOutput` mediante ranura *latest-wins* sin bloquear el hilo de procesado, cola de órdenes hacia `core` (§6.2) y atribución del catálogo IAU-CSN (§8).

---

## Cómo leer este documento

Cada decisión lleva una etiqueta según `docs/diseno/README.md`:

- **[Decidido]**: Decidido de forma explícita en el diseño del proyecto o en los contratos previos; cuando viene de otro contrato, se cita dónde («[Decidido] en `contrato_x.md` §X»).

- **[Propuesta]**: Diseño propuesto para la interfaz gráfica (disposición de paneles, paleta de estados y esqueleto inicial), pendiente de revisión por el equipo.

- **SUPUESTO**: Parámetro o detalle pendiente de confirmar con el ROA o validar con datos reales.

- **Requisito (ROA, fecha)**: Pedido o confirmado directamente por el ROA; se respeta y no se discute aquí.

---

## 1. Principios de diseño y arquitectura de la GUI

1. **Qt aislado en `apps/gui` ([Decidido], `contexto_proyecto.md` §5 y §8.8; `arquitectura.md` D4):** Ninguna librería de `libs/*` ni `apps/cli` incluye cabeceras de Qt ni enlaza `Qt6::*`. Toda la interfaz se construye con **Qt 6 Widgets** (`QMainWindow`, `QWidget`, `QPainter`, `QLabel`, etc.).

2. **Una sola ventana con tres modos ([Decidido], `contexto_proyecto.md` §5; `estados.md` D13):** La interfaz comparte la misma estructura visual para los tres modos excluyentes (`Stars`, `Satellite`, `Beam`), adaptando únicamente los controles específicos del modo y las capas visibles del *overlay*.

3. **Sin bloqueo ni pérdida de respuesta ([Decidido], `arquitectura.md` D10):** La GUI nunca lee de disco/cámara ni ejecuta procesado. Recibe `core::FrameOutput` (`shared_ptr<const Frame>` + `result::FrameResult`) en una ranura única *latest-wins* protegida por `std::mutex` y repinta en el hilo de Qt. Las acciones del operador (parar, cambiar de modo o fijar una referencia manual) se envían al bucle de procesado mediante una cola de órdenes protegida por `std::mutex` (`arquitectura.md` §6.2).

4. **Visibilidad constante de estados, congelación y avisos ([Propuesta]):** Cuando el objetivo se pierde (`Lost`) o la montura maniobra (`Unstable`), los valores numéricos **no desaparecen ni pasan a cero**: se mantienen visibles con una etiqueta e indicador visual claro de valor congelado (`Held`) y su edad (`age_frames` / `age_s`).

---

## 2. Bocetos de la interfaz (`wireframes`) para los tres modos **[Propuesta]**

La ventana principal se divide en cuatro zonas fijas:
- **Barra superior (Sesión y Modo):** Selector de fuente (carpeta PNG; vídeo AVI y cámara en vivo `DegorasZwoASI` previstos en `fuente_fotogramas.md` §6), selector de modo (`Estrellas` | `Satélite` | `Haz láser`), selector de punto de referencia (`sensor_center`, `field_stop`, `receiver_axis`, `frame_center`, `manual`) y controles `Iniciar` / `Detener` / `Reiniciar` / `Acerca de`.

- **Lienzo central (70 % del ancho):** Imagen en vivo/serie con zoom/ajuste a ventana y el *overlay* vectorial superpuesto (`QPainter`).

- **Panel lateral derecho (30 % del ancho):**

1. **Estado del seguimiento y sesión** (indicador cromático grande, causas activas, señal de montura y contador de fotogramas descartados).

2. **Vector de desvío** (píxeles `dx`, `dy`; centroide; cielo `dAz·cos El`, `dEl`; encoder `dAz`; frescura `Fresh`/`Held` y edad).

3. **Calibración y métricas** (estado de calibración, referencia activa, FWHM, pico ADU/saturación y estado del haz láser).
  
- **Barra inferior (Diagnóstico y avisos):** Lista siempre visible de `warnings` activos (ej. `jump_check = Disabled`, `arcsec_unreliable`, `far_from_center`), estado del enlace de montura (`mount_link_lost`) e información de cámara/fotograma/hora UTC.

### 2.1 Modo Satélite (`Mode::Satellite`) — Seguimiento nominal (`Tracking`)

    +---------------------------------------------------------------------------------------------------+
    | [Fuente: Serie 28/10 v] [Modo: (•) Satélite ( ) Estrellas ( ) Haz] [Ref: sensor_center v] [▶] [■] |
    +-------------------------------------------------------------------+-------------------------------+
    |                                                                   | ESTADO DEL SEGUIMIENTO        |
    |                   +El (N)                                         | [   ● TRACKING (FRESH)    ] |
    |                    ^                                              | Sesión: Running | Input: Ok   |
    |                    |   (Círculo naranja: diafragma)               | Montura: Inactive (Enlace OK) |
    |                    |      . - ~ ~ - .                             | Descartados (dropped): 0      |
    |                    |    /   +-------+ \  <-- Cian: C-SPAD         +-------------------------------+
    |                    |   |    |  +    |  |   (Magenta: centro img)  | VECTOR DE DESVÍO              |
    |                    |   |    | /     |  |                          | Frescura: FRESH (frame #42)   |
    |                    |   |    +-------+  |                          | dx: -12.40 px | dy: +8.10 px  |
    |                    |    \      * <-- Trayectoria (amarillo)       | Centroide: (3111.1, 2095.6)   |
    |                    |      ' - _ _ - '                             | dAz·cos(El):  -23.75"         |
    |                    +-------------------> +Az (E)                  | dEl:          -15.97"         |
    |                                                                   | dAz (encoder):-33.59"         |
    |   [ 50" |-----| ] (Escala en arcsec)                              +-------------------------------+
    |                                                                   | CALIBRACIÓN Y MÉTRICAS        |
    |                                                                   | Calib: Ready (Provisional)    |
    |                                                                   | Ref: sensor_center (3123.5,.) |
    |                                                                   | FWHM: 2.2 px (4.25")          |
    |                                                                   | Pico: 41120 ADU | Sat: No     |
    |                                                                   | Haz láser (sec.): No visto    |
    +-------------------------------------------------------------------+-------------------------------+
    | Cámara: ASI2600MM | Frame #42 | 2026-12-07T18:30:12.450Z (Measured) | Avisos: Ninguno             |
    +---------------------------------------------------------------------------------------------------+

**Particularidades en Modo Satélite:**
- El objetivo principal se dibuja con retícula roja en su centroide actual y estela amarilla con las posiciones previas (`trajectory`).

- El haz láser actúa como detección secundaria: si `laser_beam.beam_seen == true`, se dibuja su marca sin alterar el estado del satélite (`estados.md` §10).

- Se muestra un botón auxiliar **«Marcar referencia manual»** por si el operador desea fijar una referencia clicando sobre la imagen (`ReferenceOrigin::Manual`).

### 2.2 Modo Estrellas (`Mode::Stars`) — Búsqueda / Seguimiento con *Plate Solving*

    +---------------------------------------------------------------------------------------------------+
    | [Fuente: Serie 28/10 v] [Modo: ( ) Satélite (•) Estrellas ( ) Haz] [Ref: sensor_center v] [▶] [■] |
    +-------------------------------------------------------------------+-------------------------------+
    |                                                                   | ESTADO DEL SEGUIMIENTO        |
    |        (o) Estrella campo (verde)                                 | [   ● TRACKING (FRESH)    ] |
    |                                                                   | Plate Solving: Resuelto (WCS) |
    |                    +El                                            | Montura: Inactive (Enlace OK) |
    |                     ^        (o) Estrella campo (verde)           | Descartados (dropped): 2      |
    |                     |                                             +-------------------------------+
    |                     |      [+] <-- Estrella principal (ROJO)      | VECTOR DE DESVÍO              |
    |                     |       |      (identificada por WCS)         | Frescura: FRESH (frame #18)   |
    |                     |       +---> +Az                             | dx:  +3.20 px | dy: -1.85 px  |
    |                                                                   | Centroide: (3126.7, 2085.6)   |
    |               (o) Estrella campo (verde)                          | dAz·cos(El):   +6.18"         |
    |                                                                   | dEl:           +3.58"         |
    |   [ 50" |-----| ]                                                 | dAz (encoder): +8.74"         |
    |                                                                   +-------------------------------+
    |                                                                   | CALIBRACIÓN Y MÉTRICAS        |
    |                                                                   | Estrellas detectadas: 14      |
    |                                                                   | Seeing (FWHM): 2.70"          |
    |                                                                   | Pico: 38900 ADU | Sat: No     |
    |                                                                   | Haz láser (sec.): Visto (x,y) |
    +-------------------------------------------------------------------+-------------------------------+
    | Cámara: ASI2600MM | Frame #18 | 2026-12-07T18:31:04.120Z (Measured) | Avisos: Ninguno             |
    +---------------------------------------------------------------------------------------------------+

**Particularidades en Modo Estrellas:**
- Pinta todas las estrellas secundarias de campo (`result.stars`) con círculos/cruces **verdes** y destaca únicamente la estrella principal identificada tras *plate solving* en **rojo** (`contexto_proyecto.md` §4).

- Muestra el estado de resolución astrométrica y el número total de estrellas detectadas en el campo.

### 2.3 Modo Haz Láser (`Mode::Beam`) — Detección intermitente del haz

    +---------------------------------------------------------------------------------------------------+
    | [Fuente: Cámara Live v] [Modo: ( ) Satélite ( ) Estrellas (•) Haz] [Ref: receiver_axis v] [▶] [■] |
    +-------------------------------------------------------------------+-------------------------------+
    |                                                                   | ESTADO DEL SEGUIMIENTO        |
    |                    +El                                            | [ ⏸ TRACKING (HELD - 4 fr) ] |
    |                     ^                                             | Haz en este frame: NO VISTO   |
    |                     |      +-------+                              | Montura: Inactive (Enlace OK) |
    |                     |      |  +    | <-- Centro receptor (magenta)| Descartados (dropped): 0      |
    |                     |      |  (x) <-- Último haz congelado (ámbar)+-------------------------------+
    |                     |      +-------+     (origen: frame #105)     | VECTOR DE DESVÍO (CONGELADO)  |
    |                     |                                             | Frescura: HELD (hace 4 fr/1.1s)|
    |                     +-------------------> +Az                     | dx:  +1.10 px | dy: +0.50 px  |
    |                                                                   | Centroide: (1921.1, 1080.5)   |
    |   [ 10" |-----| ]                                                 | dAz·cos(El):   +0.08"         |
    |                                                                   | dEl:           -0.04"         |
    |                                                                   | dAz (encoder): +0.11"         |
    +-------------------------------------------------------------------+-------------------------------+
    | Cámara: ASI585MC | Frame #109 | 2026-12-07T18:35:00.800Z (Measured) | Avisos: Haz intermitente      |
    +-------------------------------------------------------------------+-------------------------------+

**Particularidades en Modo Haz Láser:**
- Según `estados.md` §7.5 (requisito ROA 05/12), el haz no siempre se ve y **no pasa a `Lost` por dejar de verse** (`lose_frames` sin límite). La interfaz destaca si el haz está presente en el fotograma actual (`laser_beam.beam_seen`) y mantiene congelado (`Held`) el último centroide válido cuando el pulso no aparece.

- Muestra el estado de la futura señal informativa `laser_firing` (`NotConfigured`, `Inactive`, `Active`).

---

## 3. Especificación del *Overlay* de referencia del ROA (`contexto_proyecto.md` §4) **[Decidido / Propuesta]**

Todos los elementos gráficos se dibujan en coordenadas de píxel del fotograma escaladas proporcionalmente al tamaño del widget en pantalla (manteniendo la relación de aspecto).

| Elemento del overlay | Color exacto (`contexto_proyecto.md` §4) | Código RGB / Hex **[Propuesta]** | Geometría y comportamiento visual |
| :--- | :--- | :--- | :--- |
| **Estrella / objetivo principal** | **Rojo** | `#FF2A2A` (`Qt::red`) | Cruz + círculo centrado en `(vector.centroid_x_px, vector.centroid_y_px)`. Si `freshness == Held`, se dibuja con trazo discontinuo para indicar posición congelada. |
| **Otras estrellas de campo** | **Verde** | `#00E676` (`Qt::green`) | Círculos pequeños en cada entrada `(x_px, y_px)` de `result.stars` (activo principalmente en modo `Stars`). |
| **Trayectoria del objetivo** | **Amarillo** | `#FFD600` (`Qt::yellow`) | Polilínea que une las coordenadas `(centroid_x_px, centroid_y_px)` de los fotogramas válidos acumulados en la sesión (solo coordenadas en memoria, nunca copias de imagen; `arquitectura.md` §6.2). |
| **Centro de imagen / referencia** | **Magenta** | `#FF00FF` (`Qt::magenta`) | Cruz fina en el centro geométrico del fotograma y marca de la referencia activa `(reference.x_px, reference.y_px)`. |
| **Diafragma de campo (`field_stop`)** | **Naranja** | `#FF9100` | Circunferencia centrada en `(reference.x_px, reference.y_px)` con radio `reference.radius_px` (visible cuando `radius_px` tiene valor). |
| **Campo del C-SPAD** | **Cian** | `#00E5FF` (`Qt::cyan`) | Región/círculo del campo efectivo del detector C-SPAD centrada en el eje del receptor. |
| **Ejes `+Az` y `+El`** | **Blanco / Cian claro** con etiquetas | `#FFFFFF` | Dos flechas ortogonales en una esquina del lienzo rotadas según el ángulo `roll_deg` de la cámara (`-0.76°` en RASA-8, `+1.0°` en SFEL-RX600; `+El` hacia arriba, `+Az` hacia la derecha). |
| **Escala en arcosegundos** | **Blanco** con fondo semitransparente | `#FFFFFF` sobre `rgba(0,0,0,160)` | Barra gráfica graduada en la esquina inferior izquierda cuya longitud en píxeles corresponde a un valor redondo en arcsec (ej. `50"` en RASA, `10"` en SFEL), calculada a partir de la escala de calibración. Oculta con aviso si no hay escala utilizable. |
| **Texto resumen en imagen** | **Blanco / Amarillo** | `#FFFFFF` / `#FFD600` | Bloque compacto en esquina superior izquierda con centroide `(x, y)` en px y desvío `(dx, dy)` en px y `(dAz·cos El, dEl, dAz)` en arcsec (`contexto_proyecto.md` §4). |
| **Candidato descartado («sin usar»)** | **Gris / Ámbar tenue** **[Propuesta]** | `#9E9E9E` (discontinuo) | Si en `Unstable` o con `MountSignal::Active` existe una detección candidata no incorporada al `vector` (`estados.md` §7.2), se pinta como cruz discontinua gris para diagnóstico sin confundirla con el objetivo confirmado. |

---

## 4. Visualización de estados, fotogramas descartados y casos límite **[Propuesta]**

### 4.1 Estados de seguimiento (`tracking::TrackState`)

El panel superior derecho muestra un distintivo de estado de alto contraste acompañado de su subestado (`freshness` y causas):

| Estado (`track_state`) | Color del distintivo | Texto mostrado al operador | Comportamiento de las etiquetas numéricas |
| :--- | :--- | :--- | :--- |
| **`Searching`** | Azul (`#1976D2`) | `BUSCANDO OBJETIVO` (`confirm_count / M`) | Etiquetas de desvío muestran `--` (`vector == null`, `estados.md` §7.3 I3). |
| **`Tracking`** (con `Fresh`) | Verde (`#2E7D32`) | `SIGUIENDO (ACTIVO)` | Muestra valores actuales en blanco/verde brillante (`age_frames = 0`). |
| **`Tracking`** (1 a N−1 fallos, `Held`) | Verde con borde ámbar | `SIGUIENDO (RETENIDO · miss k/N)` | Mantiene el último desvío en ámbar indicando `Congelado (hace X frames)`. |
| **`Unstable`** | Ámbar / Naranja (`#EF6C00`) | `INESTABLE` + causas (`MountSignal`, `Jump`, `Blur`, `GlobalChange`, `Settling`) | Mantiene congelado el último vector (`Held`) con su edad; no actualiza con el fotograma inestable. |
| **`Lost`** | Rojo (`#C62828`) | `PERDIDO` + causa (`TargetNotFound`, `NoImage`, `SeriesInconsistent`, `UnstableTimeout`) | **Nunca borra los números ni cierra la ventana** (`contexto_proyecto.md` §5): muestra el último vector congelado (`Held`) con su edad (`age_frames` y `age_s`). |

### 4.2 Contador de fotogramas descartados y estado de sesión

- **Fotogramas descartados (`counters.dropped`):** Se muestra siempre visible en el bloque de estado bajo la etiqueta **`Descartados (Realtime): N`** (`estados.md` §5.2 y `contrato_salida.md` §2). En modo `Fast` permanece en `0`; en modo `Realtime` sube cuando `PacedSource` salta fotogramas para mantener la cadencia, resaltándose en ámbar si aumenta de forma sostenida.
- **Estado de sesión (`session_state`):** Etiqueta dedicada (`Running`, `Finished`, `Failed`). Al llegar a `Finished` o `Failed` conserva en pantalla el último fotograma y el último `FrameResult` sin cerrar la aplicación.
- **Casos degradados de calibración o elevación (`contrato_salida.md` §4):**
  - Si `dAz_arcsec` es `null`, la etiqueta `dAz (encoder)` muestra `N/D` junto al motivo legible de `daz_reason` (`Sin elevación`, `Cerca del cénit`, `Sin calibración`).
  - Si `arcsec_unreliable == true` (`MismatchAccepted`), los valores en arcsec llevan el icono `⚠` y color ámbar.
  - Si `far_from_center == true`, se resalta un aviso de pérdida de precisión lineal.
  - Si `reference.status == Assumed` (ej. `receiver_axis` centrado por supuesto del ROA; `calibracion.md` §4.1 y §4.3) o `reference.origin == Json` (valor inicial de `field_stop` sin medida de sesión), la etiqueta de referencia lo indica explícitamente (`(Supuesto)` / `(Inicial JSON)`).

---

## 5. Campos de `result::FrameResult` (#15) que consume la interfaz

La GUI **no lee directamente** ficheros JSON ni estructuras internas de `core` o `calibration`: consume únicamente `core::FrameOutput` (`frame` + `result::FrameResult` definido en `docs/diseno/contrato_salida.md` §2):

| Bloque en `FrameResult` | Campos utilizados por `apps/gui` | Para qué los usa la interfaz |
| :--- | :--- | :--- |
| **Identificación y tiempo** | `camera_id`, `mode`, `frame_index`, `timestamp_utc`, `time_quality` | Cabecera/barra inferior y selección de parámetros visuales por cámara (escala y giro de ejes). |
| **Estados y señales** | `session_state`, `input_status`, `track_state`, `unstable_causes`, `lost_cause`, `mount_signal`, `mount_link_lost`, `laser_firing` | Distintivo principal de estado, indicadores de enlace de montura y estado del disparo láser. |
| **Contadores** | `counters.confirm_count`, `counters.miss_count`, `counters.dropped` | Progreso de confirmación/pérdida y contador obligatorio de **fotogramas descartados**. |
| **Calibración y referencia** | `calibration_state`, `calibration_provisional`, `reference.name`, `reference.requested_name`, `reference.status`, `reference.origin`, `reference.x_px`, `reference.y_px`, `reference.radius_px` | Dibujo de la referencia (magenta), círculo del diafragma `field_stop` (naranja), etiquetas de origen/fiabilidad (`Assumed`, `Json`) y avisos si `ReferenceUnusable` o `Missing`. |
| **Vector de desvío** (`vector`) | `dx_px`, `dy_px`, `centroid_x_px`, `centroid_y_px`, `dAzCosEl_arcsec`, `dEl_arcsec`, `dAz_arcsec`, `daz_reason`, `arcsec_unreliable`, `freshness`, `source_frame_index`, `age_frames`, `age_s`, `stale`, `far_from_center` | Etiquetas numéricas de desvío, retícula roja del objetivo, historial de trayectoria amarilla e indicador de dato congelado (`Held`). |
| **Detecciones y métricas** | `target_metrics` (`fwhm_px`, `fwhm_arcsec`, `peak_adu`, `saturated`), `laser_beam` (`beam_seen`, `centroid_x_px`, `centroid_y_px`), `stars` (`x_px`, `y_px`) | Panel de métricas (alerta si `saturated == true`), marca del haz láser y estrellas de campo en verde (`stars`). |
| **Diagnóstico** | `jump_check`, `warnings` | Barra inferior de avisos permanentes (ej. `jump_check == Disabled`). |

*(Nota de licencias, `arquitectura.md` §8: el diálogo «Acerca de» de `apps/gui` incluirá la atribución al WG Star Names de la IAU por el catálogo IAU-CSN y los textos de licencia GPL-3.0-or-later y MPL-2.0).*

---

## 6. Guía: cómo leer e interpretar la interfaz

Esta sección resume qué significa cada bloque visual en pantalla para un operador o revisor que abra la ventana por primera vez.

### 6.1 Barra superior (Control de sesión y configuración)

| Control | Qué selecciona el operador | Qué ocurre en la aplicación |
| :--- | :--- | :--- |
| **Fuente** | Origen de los fotogramas (`Carpeta PNG`, `Vídeo AVI` o `Cámara ZWO ASI`). | Indica de dónde entran las imágenes. La cámara concreta (`ASI2600MM` o `ASI585MC`) no se elige aquí porque viene identificada en los datos de la propia fuente y se muestra en la barra inferior. |
| **Modo** | Objetivo principal del seguimiento: **Satélite**, **Estrellas** o **Haz láser**. | Cambia qué algoritmo lidera el seguimiento y qué capas se resaltan en el *overlay* (p. ej., estrellas de campo en verde en modo *Estrellas*, o tolerancia infinita a ausencias en modo *Haz láser*). |
| **Referencia** | El punto «cero» respecto al cual se mide el desvío (`sensor_center`, `field_stop`, `receiver_axis`, `frame_center`, `manual`). | Desplaza la cruz **magenta** en el lienzo y recalcula `(dx, dy)` y `(dAz, dEl)` respecto a ese punto. Si el punto elegido no está disponible en la calibración, pasa automáticamente a `frame_center` con aviso. |
| **Marcar Ref. Manual** | Activa la selección por ratón sobre la imagen. | El siguiente clic sobre el lienzo fija las coordenadas de la referencia `manual` para la sesión actual (no modifica los ficheros JSON de calibración). |
| **▶ Iniciar / ■ Detener / ↺ Reiniciar** | Control de reproducción y sesión. | **Iniciar** arranca el procesado; **Detener** pausa la sesión manteniendo el último fotograma en pantalla; **Reiniciar** vuelve al inicio de la serie, limpia la trayectoria amarilla y pone los contadores a cero. |
| **Acerca de** | Diálogo informativo y legal. | Muestra versión, créditos del catálogo estelar **IAU-CSN** y textos de las licencias **GPL-3.0-or-later** y **MPL-2.0**. |

### 6.2 Lienzo central (Imagen + *Overlay* vectorial)

Para interpretar los colores superpuestos sobre la imagen de un vistazo:
- **Dónde está el objetivo ahora:** busca la cruz/círculo **rojo** (si el trazo es discontinuo, la posición está congelada de un fotograma anterior).
- **Por dónde ha pasado:** sigue la línea **amarilla** (trayectoria acumulada en la sesión).
- **Hacia dónde hay que llevarlo (el «cero»):** busca la cruz **magenta** (punto de referencia activo).
- **Límites ópticos del telescopio receptor:** el círculo **naranja** marca el borde del diafragma (`field_stop`) y el **cian** el campo efectivo del detector **C-SPAD**.
- **Orientación y tamaño real en el cielo:** las flechas **`+Az` / `+El`** (rotadas según el ángulo de cámara) indican hacia dónde se mueven los ejes de la montura, y la barra inferior izquierda (**`50"`** o **`10"`**) sirve de regla visual en arcosegundos.

### 6.3 Panel lateral derecho (Estado, desvío y calibración)

1. **Bloque superior — Estado del seguimiento:**
   - **Distintivo de color:** **Azul** (`BUSCANDO`) mientras confirma el blanco; **Verde** (`SIGUIENDO`) cuando está enganchado; **Naranja** (`INESTABLE`) si la montura se mueve o la imagen sale borrosa; **Rojo** (`PERDIDO`) si el objetivo desaparece tras `N` fotogramas.
   - **Descartados (Realtime):** cuántos fotogramas se ha saltado la fuente porque el procesado iba más lento que la cadencia real (`0` en modo *Fast*).

2. **Bloque central — Vector de desvío:**
   - **Frescura (`FRESH` vs `HELD`):** si pone **`FRESH`**, los números corresponden al fotograma actual. Si pone **`HELD`** (ámbar), el sistema está reteniendo el último dato válido antes de una perturbación o pérdida y muestra cuántos fotogramas/segundos han pasado desde entonces.
   - **Tres formas de leer el desvío:**
     - `dx / dy` (**píxeles**): desplazamiento bruto sobre el sensor respecto a la referencia magenta.
     - `dAz·cos(El)` y `dEl` (**arcsec en el cielo**): separación angular real en la bóveda celeste.
     - `dAz (encoder)` (**arcsec de motor**): giro que debe aplicar el eje de acimut de la montura (aparece como `N/D` si no hay dato de elevación o si se apunta a más de `85°` cerca del cénit).

3. **Bloque inferior — Calibración y métricas:**
   - Muestra si la calibración está lista (`Ready`) o degradada, el nombre y origen de la referencia activa (indicando `(Supuesto)` o `(Inicial JSON)` si no es una medida directa), la nitidez de la imagen (`FWHM`), el pico de brillo (`ADU`, alertando si hay saturación) y si se ve el haz láser secundario.

### 6.4 Barra inferior (Telemetría de fotograma y avisos)

- **Izquierda:** Cámara activa (`ASI2600MM` o `ASI585MC`), número de fotograma (`Frame #N`) y marca temporal UTC junto con su calidad (`Measured`, `Estimated`, etc.).
- **Derecha:** Lista de **avisos activos** (por ejemplo, si el filtro de saltos está desactivado, si la escala es provisional o si se ha perdido el enlace con la montura).


## 7. Guía rápida de compilación y ejecución (MSYS2 UCRT64)

1. **Abrir el entorno de terminal:**
   Abre **MSYS2 UCRT64** (o el acceso directo `degoraspocprocvideo_ucrt64_env_launcher` en `S:\`), entra en la raíz del proyecto y asegura que las herramientas de `UCRT64` estén en el `PATH`:
   ```bash
   cd /s/workspace/degoras-slr-autocenter
   export PATH="/s/msys64/ucrt64/bin:/s/msys64/usr/bin:$PATH"
   ```

2. **Configurar CMake y compilar únicamente la GUI:**
   ```bash
   cmake -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=/s/vcpkg/scripts/buildsystems/vcpkg.cmake
   cmake --build build --target degoras_gui
   ```

3. **Lanzar la interfaz gráfica:**
   ```bash
   ./build/apps/gui/degoras_gui.exe
   ```