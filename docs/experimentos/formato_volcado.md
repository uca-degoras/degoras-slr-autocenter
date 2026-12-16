# Formato de volcado de la CLI (`§8.9`)

La CLI procesa series de imágenes o vídeos sin interfaz gráfica y vuelca los resultados de cada ejecución para comparar técnicas, reproducir pruebas y alimentar el registro de experimentos (`docs/experimentos/PLANTILLA.md`) y la memoria de I+D.

## 1. Ficheros generados por ejecución
Por cada ejecución de la CLI se generan (o actualizan según el modo de salida elegido):
- `ejecucion.json`: metadatos globales de la ejecución, configuración, cámara, modo y resumen de tiempos/coste.
- `resultados.jsonl`: un objeto JSON por fotograma procesado (JSON Lines: un JSON válido por línea), ideal para conservar estructuras anidadas y todos los campos del contrato de salida (`#15`).
- `resultados.csv`: tabla plana por fotograma orientada a análisis rápido, comparación entre técnicas y gráficas/tablas de la memoria de I+D.

## 2. Esquema de `ejecucion.json`
Contiene la información de contexto de la tanda:
- `run_id`: identificador único de la ejecución.
- `timestamp_utc`: inicio de la ejecución en ISO 8601 UTC.
- `mode`: `"stars"` | `"satellite"` | `"laser"` (modos de la aplicación).
- `camera`: identificador o perfil de cámara (p. ej. `RASA-8_ASI2600MM` o `SFEL-RX600_ASI585MC`).
- `input`: ruta o fuente de entrada y número de fotogramas procesados.
- `calibration`: referencia/parámetros de calibración y punto de referencia usado (centro del sensor, diafragma, C-SPAD + offset, etc.).
- `build`: toolchain (`ucrt64` / `clang64`), tipo de compilación (`Debug` / `Release`) y versión/commit si aplica.
- `timing_summary`: tiempos medios/totales (p. ej. ms por fotograma, excluyendo carga inicial si se mide cómputo puro).

## 3. Esquema de `resultados.jsonl`
Cada línea representa el resultado de un fotograma, alineado con el contrato de salida (`#15`) y la máquina de estados:
- `frame_index`: índice del fotograma (0-based).
- `timestamp_utc` (opcional / si disponible): hora del fotograma.
- `state`: `"searching"` | `"tracking"` | `"unstable"` | `"lost"` (en `"lost"`, se conserva el último vector válido según corresponda).
- `centroid_px`: `{ "x": <float>, "y": <float> }` (origen en esquina superior izquierda `(0,0)`, `x` a la derecha, `y` hacia abajo; `[confirmar nombres exactos con #15]`).
- `offset_px`: `{ "dx": <float>, "dy": <float> }` calculado como `objeto - referencia` (`[confirmar con #15]`).
- `offset_sky_arcsec`: `{ "d_az_cos_el": <float>, "d_el": <float> }` (corrección en cielo en segundos de arco; `[confirmar con #15]`).
- `offset_encoder_arcsec`: `{ "d_az": <float | null>, "d_el": <float | null> }` (corrección de encoder cuando se conoce la elevación; `null` si no hay elevación).
- `process_time_ms`: `<float>` (tiempo de procesado del fotograma en milisegundos).
- `extras` / campos ampliables (`[confirmar con #15]`): saturación detectada, FWHM/seeing, detección y punta del haz láser / vector al punto de apuntado, etc.

## 4. Columnas y reglas de `resultados.csv`
Reglas comunes del CSV para evitar ambigüedades:
- **Codificación:** UTF-8 (sin BOM).
- **Separador:** coma `,` y fin de línea estándar (`\n` o según configuración del escritor).
- **Valores ausentes o no aplicables:** campo vacío `""` (nunca texto libre ambiguo como `"N/A"` en columnas numéricas).
- **Unidades y signos:**
  - Coordenadas en píxeles (`px`): base 0, `x` creciente a la derecha, `y` creciente hacia abajo.
  - Desvíos: siempre `objeto - referencia`.
  - Ángulos en segundos de arco (`arcsec` / `″`): corrección en cielo (`d_az_cos_el`, `d_el`) y de encoder (`d_az` cuando haya elevación).
  - Tiempos: milisegundos (`ms`).

Columnas base propuestas (a alinear con `#15`):
`run_id,frame_index,timestamp_utc,state,centroid_x_px,centroid_y_px,dx_px,dy_px,d_az_cos_el_arcsec,d_el_arcsec,d_az_enc_arcsec,process_time_ms,saturated,laser_detected`

## 5. Relación con la plantilla de experimentos (`PLANTILLA.md`)
- Los parámetros fijos de la prueba van a **Parámetros** y **Datos usados**; la CLI los deja trazados en `ejecucion.json`.
- Los tiempos de procesado van a **Coste por fotograma** y **Métrica**.
- Los resúmenes o comparativas entre técnicas se apoyan en `resultados.csv` y se documentan en **Resultado**, **Comparación con lo esperado** y **Decisión** dentro de `AAAA-MM-DD_tema.md`.
