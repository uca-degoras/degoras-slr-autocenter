# Formato de volcado de la CLI (`§8.9`)

La CLI procesa series de imágenes o vídeos sin interfaz gráfica y vuelca los resultados de cada ejecución para comparar técnicas, reproducir pruebas y alimentar el registro de experimentos (`docs/experimentos/PLANTILLA.md`) y la memoria de I+D.

## 1. Ficheros generados por ejecución

Por cada ejecución de la CLI se generan (o actualizan según el modo de salida elegido):

- `ejecucion.json`: metadatos globales de la ejecución, configuración, cámara, modo y resumen de tiempos/coste.
- `resultados.jsonl`: un objeto JSON por fotograma procesado (JSON Lines: un JSON válido por línea), alineado íntegramente con la serialización de `result::FrameResult` del contrato de salida (`#15`, actualizado con `#75`).
- `resultados.csv`: tabla plana por fotograma orientada a análisis rápido, comparación entre técnicas y gráficas/tablas de la memoria de I+D.

## 2. Esquema de `ejecucion.json`

Contiene la información de contexto de la tanda:

- `run_id`: identificador único de la ejecución.
- `timestamp_utc`: inicio de la ejecución en formato ISO 8601 UTC (`YYYY-MM-DDTHH:MM:SS.sssZ`).
- `mode`: `"Stars"` | `"Satellite"` | `"Beam"` (modos de `tracking::Mode` según `#15`).
- `camera_id`: identificador de cámara (p. ej. `"ASI2600MM"` o `"ASI585MC"`).
- `input`: ruta o fuente de entrada y número de fotogramas procesados.
- `calibration`: referencia/parámetros de calibración (`calibration_state`, `calibration_provisional` y punto de referencia usado: `sensor_center`, `field_stop`, `receiver_axis`, `frame_center` o `manual`).
- `build`: toolchain (`ucrt64` / `clang64`), tipo de compilación (`Debug` / `Release`) y versión/commit si aplica.
- `timing_summary`: tiempos medios/totales (p. ej. `read_ms` y `process_ms` medios por fotograma, excluyendo carga inicial si se mide cómputo puro).

## 3. Esquema de `resultados.jsonl`

Cada línea representa el resultado de un fotograma, serializando directamente `result::FrameResult` (`#15`) sin lanzar excepciones y convirtiendo cualquier valor no finito (`NaN`/infinito) a `null`:

- **Identificación y tiempo:**
  - `camera_id`: `"ASI2600MM"` | `"ASI585MC"`.
  - `mode`: `"Stars"` | `"Satellite"` | `"Beam"`.
  - `frame_index`: índice del fotograma (0-based).
  - `timestamp_utc`: hora UTC del fotograma en ISO 8601 (`YYYY-MM-DDTHH:MM:SS.sssZ`), o `null` si no se conoce.
  - `time_quality`: `"Measured"` | `"Estimated"` | `"Unknown"`.
- **Estado y señales:**
  - `session_state`: `"Running"` | `"Finished"` | `"Failed"`.
  - `input_status`: `"Ok"` | `"NoImage"` | `"Finished"` | `"Failed"`.
  - `track_state`: `"Searching"` | `"Tracking"` | `"Unstable"` | `"Lost"`.
  - `unstable_causes_mask` y `unstable_causes`: máscara y lista legible (`"MountSignal"`, `"Jump"`, `"Blur"`, `"GlobalChange"`, `"Settling"`).
  - `lost_cause`: `"None"` | `"TargetNotFound"` | `"NoImage"` | `"SeriesInconsistent"` | `"UnstableTimeout"`.
  - `mount_signal`: `"NotConfigured"` | `"Inactive"` | `"Active"` (`mount_link_lost`: booleano).
  - `laser_firing`: `"NotConfigured"` (o estado configurado).
- **Contadores y diagnóstico:**
  - `counters`: `confirm_count`, `miss_count`, `stable_count`, `holdoff_remaining`, `unstable_elapsed_frames`, `dropped`, `resets`.
  - `transition`: transición ocurrida en este paso o `null`.
  - `jump_check`: `"ArcsecScale"` | `"PixelThreshold"` | `"Disabled"`.
  - `warnings`: lista de avisos activos en este fotograma.
- **Calibración y referencia:**
  - `calibration_state`: `"Ready"` | `"Missing"` | `"Mismatch"` | `"MismatchAccepted"` | `"ReferenceUnusable"`.
  - `calibration_provisional`: booleano.
  - `reference`: `{ "name", "requested_name", "status", "origin", "x_px", "y_px", "radius_px" }`.
- **Vector de desvío (`vector`, `null` en `Searching` sin detección previa):**
  - `dx_px`, `dy_px` (convención `objeto - referencia`).
  - `centroid_x_px`, `centroid_y_px` (base 0, `x` a la derecha, `y` hacia abajo).
  - `dAzCosEl_arcsec`, `dEl_arcsec`, `dAz_arcsec` (`null` si no se puede calcular), `daz_reason` (`"None"` | `"ElevationUnavailable"` | `"NearZenith"` | `"CalibrationWithheld"`), `arcsec_unreliable`.
  - `freshness` (`"Fresh"` | `"Held"`), `source_frame_index`, `age_frames`, `age_s`, `stale`, `far_from_center`.
- **Métricas y detecciones ampliables:**
  - `target_metrics`: `{ "fwhm_px", "fwhm_arcsec", "peak_adu", "saturated" }` (o `null`).
  - `laser_beam` (actualizado con `#75`): `{ "beam_seen", "tip_x_px", "tip_y_px", "aim_x_px", "aim_y_px", "aim_offset_arcsec", "correction", "correction_reason" }`.
  - `stars`: lista de `{ "x_px", "y_px", "fwhm_px" }` (en modo `Stars`).
- **Campos específicos de volcado CLI (`arquitectura.md` §6.5, D18):**
  - `read_ms`: `<float>` (tiempo dentro de `read()` para obtener el fotograma, en milisegundos, para medir la lectura anticipada).
  - `process_ms`: `<float>` (tiempo de `Pipeline::step` para procesar el fotograma, en milisegundos).
  - `error`: `<string | null>` (opcional; detalle del fallo cuando `input_status == "NoImage"`, `session_state == "Failed"` o se produzca un error de lectura/procesado; `null` en caso nominal).

## 4. Columnas y reglas de `resultados.csv`

Reglas comunes del CSV para evitar ambigüedades:

- **Codificación:** UTF-8 (sin BOM).
- **Separador de columnas:** coma `,` y fin de línea estándar (`\n` o según configuración del escritor).
- **Separador decimal:** punto `.` obligatorio (nunca coma decimal, para evitar conflictos con configuraciones regionales en español de Excel/pandas).
- **Formato de fecha y hora (`timestamp_utc`):** ISO 8601 UTC (`YYYY-MM-DDTHH:MM:SS.sssZ`), o vacío `""` si `time_quality == "Unknown"`.
- **Valores ausentes o no aplicables (`null`):** campo vacío `""` (nunca texto libre ambiguo como `"N/A"` en columnas numéricas). En particular, las columnas `correction_*` quedan vacías cuando `correction` es `null`.
- **Unidades y signos:**
  - Coordenadas en píxeles (`px`): base 0, `x` creciente a la derecha, `y` creciente hacia abajo.
  - Desvíos: siempre `objeto - referencia`.
  - Ángulos en segundos de arco (`arcsec` / `″`): `dAzCosEl_arcsec`, `dEl_arcsec` y `dAz_arcsec` (cuando haya elevación y calibración válida), así como los campos aplanados del modo `Beam` (`aim_offset_daz_cos_el`, `aim_offset_del`, `correction_dAzCosEl_arcsec`, `correction_dEl_arcsec`, `correction_dAz_arcsec`).
  - Tiempos: milisegundos (`ms`) para `read_ms` y `process_ms`.

Columnas base alineadas con `#15`, `#75` y `arquitectura.md` §6.5 (D18) (con `aim_offset_arcsec` y `correction` aplanados en columnas escalares):

`run_id,frame_index,timestamp_utc,time_quality,input_status,track_state,freshness,centroid_x_px,centroid_y_px,dx_px,dy_px,dAzCosEl_arcsec,dEl_arcsec,dAz_arcsec,daz_reason,read_ms,process_ms,saturated,beam_seen,tip_x_px,tip_y_px,aim_x_px,aim_y_px,aim_offset_daz_cos_el,aim_offset_del,correction_dx_px,correction_dy_px,correction_dAzCosEl_arcsec,correction_dEl_arcsec,correction_dAz_arcsec,correction_reason,error`

## 5. Relación con la plantilla de experimentos (`PLANTILLA.md`)

- Los parámetros fijos de la prueba van a **Parámetros** y **Datos usados**; la CLI los deja trazados en `ejecucion.json`.
- Los tiempos de lectura y procesado (`read_ms`, `process_ms`) van a **Coste por fotograma** y **Métrica**.
- Los resúmenes o comparativas entre técnicas se apoyan en `resultados.csv` y se documentan en **Resultado**, **Comparación con lo esperado** y **Decisión** dentro de `AAAA-MM-DD_tema.md`.
