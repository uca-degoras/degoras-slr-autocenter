# Problemas lógicos y cambios propuestos en `prototipo_satelite.py`

Listado de los fallos funcionales detectados en [prototipo_satelite.py](prototipo_satelite.py) y las soluciones concretas propuestas para resolverlos.

---

## 1. Detección local de saturación (`objeto_esta_saturado` y `bbox_raw`)
- **Problema:** Aunque el conteo global de píxeles saturados (`>= 255`) coincide con `ground_truth.json`, la saturación local de estrellas emparejadas da `TP=0, FN=12` en `01_rasa_tenue_campo_denso_laser` y `TP=0, FN=9` en `02_rasa_seguimiento_estrellas_trazo`.
- **Cambio propuesto:**
  - Verificar en `main` el mapeo `bbox_proc -> bbox_raw` y asegurar que la comprobación en crudo cubra al menos un entorno mínimo alrededor del centroide medido (p. ej. `max(bbox_raw, caja_centroide ± r_sat)`), además de revisar si la estrella saturada se está descartando o fragmentando antes de llegar al emparejamiento.

## 2. Pérdida del canal verde en `585MC` (`bayer_sum_2x2`)
- **Problema:** Sumar `R + G1 + G2 + B` en una única imagen gris destruye la información cromática del mosaico Bayer RGGB, impidiendo separar el resplandor verde difuso del láser (`532 nm`) en capturas reales de `585MC` (`contexto_proyecto.md` §3).
- **Cambio propuesto:**
  - Extraer y conservar los subplanos `(R, G1, G2, B)` a resolución mitad antes de sumarlos, calculando `G = 0.5 * (G1 + G2)` y el mapa de exceso de verde `G - k * (R + B) / 2` (con `k = mediana(G) / mediana((R + B) / 2)` dentro del diafragma) para detectar/descartar el resplandor láser por separado de la imagen suma usada para centroides.

## 3. Saltos artificiales en el mapa de fondo (`fondo_rejilla_celdas`)
- **Problema:** Asignar un valor constante de `bg` y `sigma` a cada bloque de `128×128` genera discontinuidades en los bordes de celda, alterando la detección y los residuos en objetos que cruzan o caen cerca del límite de celda.
- **Cambio propuesto:**
  - Sustituir la asignación constante por bloques por **interpolación bilineal** entre los centros de las celdas vecinas (replicando `dpot::detection::BackgroundGrid`), manteniendo el respaldo de fondo global en celdas con pocos píxeles válidos dentro de la máscara del diafragma.

## 4. Pérdida de satélites tenues y trazos en `detectar_picos_detect_stars`
- **Problema:** Exigir `vecinos_enc >= 2` por encima de `bg + 3.0 * sigma` hace que satélites puntuales submuestreados de `SNR ~2.6` en `RASA` no superen el filtro, y no está adaptado a trazos alargados.
- **Cambio propuesto:**
  - Permitir ajustar o relajar el criterio de vecinos en `RASA` (p. ej. `vecinos_enc >= 1` a `2.0 * sigma` o detección sobre imagen ligeramente suavizada con `sigma_gauss ~0.8–1.0` tras medir saturación en bruto) y documentar explícitamente su límite frente a `detectar_blobs`.

## 5. Falsos negativos en `SNR ~2.6` y fragmentación de trazos en `detectar_blobs`
- **Problema:** Con `k=3.5`, `min_pixels=4` y sin suavizado previo, pierde el satélite en `01` (`TP=0, FN=12`) y fragmenta/pierde estrellas en trazo de `22 px` en `02` (`TP=10, FN=1205`). Además, el BFS en Python puro penaliza el tiempo por fotograma.
- **Cambio propuesto:**
  - Sustituir el BFS en Python por `cv2.connectedComponentsWithStats` (OpenCV está permitido en experimentos Python).
  - Evaluar umbralización sobre una copia suavizada con filtro gaussiano suave (`sigma ~0.8–1.2` en `RASA`, mayor o con binning en `585MC`), usando `k` y `min_pixels` diferenciados por cámara (p. ej. `k ~2.5–3.0`, `min_pixels = 2–3` en `RASA` tras suavizado).
  - Añadir fusión/agrupación de fragmentos colineales cercanos (cierre morfológico direccional o distancia entre extremos/ángulos compatibles) cuando existan trazos largos.

## 6. Inestabilidad y modelo incompleto en `centroide_gaussiano_2d` / `_gauss_newton_isotropica`
- **Problema:** Solo ajusta una gaussiana isotrópica (inadecuada para trazos), usa `lam = 1e-2` fijo y acepta pasos sin comprobar si reducen el error cuadrático, provocando divergencias (`p95 = 1.494 px` en `01`, `máx = 19.016 px` en `06`) y disparando el tiempo a `108.98 ms/frame`.
- **Cambio propuesto:**
  - Implementar **Levenberg-Marquardt** real: solo aceptar `p_new` si `sum(res_new^2) < sum(res^2)` (reduciendo `lam`); en caso contrario rechazar el paso y aumentar `lam`.
  - Acotar `amp > 0`, `bg >= 0` y `sigma` dentro de límites físicos por cámara, descartando el ajuste (con fallback a `win`/`cog`) si no converge o empeora el residuo.
  - Añadir variante de gaussiana 2D **elíptica rotada** (`sigma_x, sigma_y, theta`) para candidatos con `elongation > 1.8`, o usar `scipy.optimize.least_squares` en el prototipo para comparar precisión sin sesgos de implementación.

## 7. Filtrado de haz láser frágil (`filtrar_haz_laser`)
- **Problema:** Depende de que el haz forme un único blob conexo alargado; no filtra el resplandor verde difuso de `585MC` real y su regla `_toca_borde` puede descartar falsamente estrellas o satélites reales cercanos al borde del diafragma.
- **Cambio propuesto:**
  - Separar el criterio por cámara:
    - En `RASA`: exigir además de `elongation` / tamaño que el objeto no tenga perfil puntual ni movimiento estelar consistente en la secuencia, evitando marcar como láser blobs cortos en el borde.
    - En `585MC`: usar el mapa de exceso de verde (`G - k*(R+B)/2`) para identificar regiones contaminadas por el resplandor del haz en lugar de depender solo de la geometría del blob.

## 8. Falsos positivos masivos y fallo en campo vacío en `clasificar_frame` / `_predecir_posicion`
- **Problema:**
  1. En `04_rasa_sin_satelite_control_fp` (sin satélite) marca satélite en **9/10 frames** (`FP=9, TN=1`), porque cualquier residuo de movimiento `> umbral_mov` en un único frame se etiqueta como `"satelite"`.
  2. `historial_satelite` se actualiza con detecciones no confirmadas, propagando errores iniciales.
  3. En `585MC` con `0–1` estrella (`len(emparejamientos) < 2` y `len(validos) == 1` sin historial), devuelve siempre `None`.
- **Cambio propuesto:**
  - **Confirmación temporal (M de N frames):** no etiquetar ni fijar un candidato como `"satelite"` definitivo en `historial_satelite` hasta observar una trayectoria coherente (desplazamiento y dirección consistentes, `resid > umbral`) durante al menos `2–3` fotogramas consecutivos (p. ej. tracker de hipótesis candidatas).
  - **Control de falsos positivos:** si ningún candidato mantiene velocidad/residuo coherente respecto al campo estelar o supera un SNR mínimo tras confirmación, devolver `None` (no forzar un ganador por frame).
  - **Caso `585MC` con 0–1 estrella:** cuando `len(validos) == 1` o `len(emparejamientos) == 1`, evaluar el desplazamiento del candidato entre `t-1` y `t` (o su movimiento coherente en 2–3 frames) frente al criterio de velocidad mínima / ausencia de campo estelar en vez de descartar por falta de 2 pares.

## 9. Evaluación errónea de trazos largos en `evaluar_contra_ground_truth`
- **Problema:** `radio_match = min(40.0, max(4.0, fwhm_gt))` fija `4.0 px` en `RASA` (`fwhm_gt ~1.4 px`). Cuando las estrellas dejan trazos de `14–22 px`, cualquier fragmentación o desplazamiento del pico respecto al punto medio del trazo se cuenta simultáneamente como `FP` y `FN`.
- **Cambio propuesto:**
  - Calcular `radio_match` en función de la longitud real del trazo cuando exista (`max(4.0, fwhm_gt, 0.5 * trail_px + 2.0)` o leyendo la longitud de trazo si está disponible / estimándola por la elongación del objeto), separando el error de detección de la precisión del centroide del satélite.
