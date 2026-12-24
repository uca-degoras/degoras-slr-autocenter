# Guía de trabajo: Issue #27 (Plan #14) — Detección y centroide del satélite

- **Rama creada:** `issue-27-deteccion-satelite` (parte de `issue-26-imagenes-sinteticas`, commit `1459e6e`).
- **Issue en plan:** `14` en [plan-issues.md](file:///s:/workspace/degoras-slr-autocenter/docs/plan-issues.md#L216-L227) (`#27` en GitHub).
- **Revisores:** Mireya y Juan.
- **Requisitos que cubre:** [contexto_proyecto.md](file:///s:/workspace/degoras-slr-autocenter/docs/contexto_proyecto.md#L75-L100) (§5 modo satélite relativo al centro de referencia; §6 flujo de procesado).

> [!IMPORTANT]
> Antes de abrir la Pull Request de esta issue, cuando la PR de la `#26` (`issue-26-imagenes-sinteticas`) se haya fusionado en `main`, actualiza esta rama con `main` (`git merge main` o `git rebase main`) para que el diff de la PR contenga únicamente los ficheros de la `#27`.

---

## 1. QUÉ TIENES QUE HACER

### 1.1 Entregables en el repositorio
1. **Scripts de prototipo en `prototypes/python/`**, marcados como **PRUEBA** en su docstring/cabecera (siguiendo [prototypes/python/README.md](file:///s:/workspace/degoras-slr-autocenter/prototypes/python/README.md)), por ejemplo:
   - Un script principal reproducible que ejecute el pipeline de evaluación sobre series sintéticas (`ground_truth.json`) y series reales del 28/10 (por ejemplo `prototypes/python/prototipo_satelite.py` o modularizado si lo ves más limpio).
   - Actualiza [prototypes/python/README.md](file:///s:/workspace/degoras-slr-autocenter/prototypes/python/README.md) enlazando el script y su entrada del registro de experimentos.
2. **Entrada(s) en `docs/experimentos/`** (p. ej. `docs/experimentos/2026-12-XX_deteccion_satelite.md`) usando la plantilla del equipo (ver §1.5), documentando **tanto la técnica elegida como todas las descartadas** y sus resultados numéricos.

---

### 1.2 Datos con los que debes probar y validar

#### A) Series sintéticas de la Issue #26 ([generar_sinteticas.py](file:///s:/workspace/degoras-slr-autocenter/prototypes/python/generar_sinteticas.py))
Ya tienes dos muestras pequeñas en `tests/data/sinteticas/rasa_muestra/` y `tests/data/sinteticas/585mc_muestra/`, pero **no son suficientes** para cubrir todos los casos de la issue. Genera baterías temporales en `out/` (carpeta ya ignorada por `.gitignore`) cubriendo las dos cámaras:

```powershell
# 1. RASA con estrellas en trazo (montura siguiendo satélite) y satélite lento
python prototypes/python/generar_sinteticas.py --camera RASA --num-frames 15 --width 1024 --height 1024 --star-trail-px 14 --satellite-snr 4.0 --satellite-vel 0.8 -0.4 --saturate --seed 15 --out-dir out/rasa_trazos

# 2. RASA con estrellas puntuales y satélite rápido (satélite en trazo)
python prototypes/python/generar_sinteticas.py --camera RASA --num-frames 15 --width 1024 --height 1024 --star-trail-px 0 --satellite-snr 4.5 --satellite-vel 6.0 -3.0 --saturate --seed 16 --out-dir out/rasa_sat_rapido

# 3. RASA límite de detección (SNR muy bajo) y control de falsos positivos (sin satélite + con haz)
python prototypes/python/generar_sinteticas.py --camera RASA --num-frames 10 --width 512 --height 512 --satellite-snr 2.8 --seed 71 --out-dir out/rasa_muy_tenue
python prototypes/python/generar_sinteticas.py --camera RASA --num-frames 10 --width 512 --height 512 --satellite-snr 0 --laser-beam --saturate --seed 72 --out-dir out/rasa_sin_satelite

# 4. 585MC (Bayer RGGB, sobremuestreada ~35.6 px FWHM, con diafragma y sin él)
python prototypes/python/generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --satellite-snr 4.5 --satellite-vel 2.0 -1.0 --saturate --seed 21 --out-dir out/585mc_diafragma
python prototypes/python/generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --sky-bg 3.0 --no-field-stop --satellite-snr 4.5 --saturate --seed 22 --out-dir out/585mc_noche
python prototypes/python/generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --satellite-snr 0 --laser-beam --saturate --seed 23 --out-dir out/585mc_sin_satelite
```

#### B) Series reales del 28/10/2026 (y pasadas del disco externo)
La issue indica explícitamente: **«Se valida también con las series reales del 28/10 (estrellas)»** (Polaris, Matar, Altair, FK5 1481 en RASA-8 y ASI585MC Pro, fuera del repo). Debes validar sobre ellas:
- Estimación de fondo/ruido real y máscara de diafragma en SFEL (`585MC`).
- Detección de saturación en bruto (especialmente en Altair/Polaris/Matar).
- Precisión/estabilidad de los centroides sobre estrellas reales.
- Que el clasificador **no produzca falsos positivos de satélite** cuando toda la secuencia son estrellas reales.

> [!NOTE]
> Ten en cuenta dos detalles importantes de las capturas reales (ver [contexto_proyecto.md](file:///s:/workspace/degoras-slr-autocenter/docs/contexto_proyecto.md#L34-L55) §3 y [fuente_fotogramas.md](file:///s:/workspace/degoras-slr-autocenter/docs/diseno/fuente_fotogramas.md#L166-L168) §3):
> - La ganancia, exposición y temperatura **cambian fotograma a fotograma dentro de una misma serie** (no reutilices el fondo del frame 0 para toda la serie), y `Brightness` (`3` en `585MC`, `1` en `RASA`) **no** debe restarse como nivel de negro.
> - En el pack del disco externo (`PARA_ALUMNOS_2026`) también hay **pasadas reales de satélites** (`STARLETTE`, `LAGEOS2`, `TERRASARX`, etc.) con maniobras de montura y obturador rodante; si tienes acceso a ellas, son muy útiles como validación adicional.

---

### 1.3 Pipeline técnico que debes probar en Python (etapa por etapa)

Apóyate directamente en las ideas y algoritmos que ya existen en `libs/dpot/` para facilitar el futuro port a C++ (issue #20 / `#44`):

#### Etapa 1 — Detección de saturación EN BRUTO (antes de filtrar)
- **Obligatorio** por criterio de terminado y por [contexto_proyecto.md](file:///s:/workspace/degoras-slr-autocenter/docs/contexto_proyecto.md#L94) (§6.2).
- Comprueba píxeles al nivel máximo (`>= 255` en RAW8, configurable por profundidad de bits) **directamente sobre la matriz cruda leída del PNG**, **antes** de:
  - Sumar celdas Bayer 2×2 en `585MC` (si sumas primero, un píxel rojo saturado a 255 con vecinos a 180 da `< 1020` y enmascara la saturación).
  - Aplicar binning, suavizado gaussiano o resta de fondo.
- Replica la idea de `dpot::measure::countSaturated` ([spot_measure.h](file:///s:/workspace/degoras-slr-autocenter/libs/dpot/includes/measure/spot_measure.h#L68-L69)): cuenta píxeles en bruto a `255` tanto globalmente (comparar con `saturated_pixels` en `ground_truth.json`) como en la caja local de cada objeto candidato para marcar `saturated = True/False`.

#### Etapa 2 — Preprocesado específico por cámara
- **`585MC` (mosaico Bayer RGGB):**
  - Replica `dpot::detection::bayerSum` ([bayer.cpp](file:///s:/workspace/degoras-slr-autocenter/libs/dpot/sources/detection/bayer.cpp#L36-L44)): suma cada bloque `2×2` en un píxel gris (resolución mitad). Al convertir el centroide a píxeles originales de imagen, usa `x_raw = 2 * x_grey + 0.5` (`dpot::detection::greyToRaw`), o en general `x_raw = k * x_k + (k - 1) / 2` para cualquier factor de reducción total `k` ([calibracion.md](file:///s:/workspace/degoras-slr-autocenter/docs/diseno/calibracion.md#L196-L207) §6.1).
  - Máscara del diafragma de campo: replica la idea de `dpot::detection::fieldMask` ([field_stop.cpp](file:///s:/workspace/degoras-slr-autocenter/libs/dpot/sources/detection/field_stop.cpp#L43-L68)) comparando esquinas oscuras vs. región central **y erosionando hacia el interior** (`mask.inner`, como hace `boxMean(..., 45) > 0.999` en `dpot`), porque el borde real del diafragma es irregular/difuso y sin erosión dispara falsos blobs.
    - *Ojo con tamaños fijos:* en imágenes reales (`3840×2160` → `1920×1080` tras `bayerSum`), `fieldMask` usa esquinas de `40×40` y centro de `200×200`; en sintéticas pequeñas (`512×512` → `256×256`), una caja central fija de `200×200` pisa la zona oscura. Adapta las cajas al tamaño de imagen (por porcentaje).
    - *Nota hacia C++:* en [calibracion.md](file:///s:/workspace/degoras-slr-autocenter/docs/diseno/calibracion.md#L228-L246) (§7) se descartó recalcular `fieldMask` en cada fotograma del bucle de `100 ms` (en noche cerrada puede no verse el círculo en un solo frame); en producción el círculo se medirá offline por sesión con `fitFieldStop` y se rasterizará. Mide el coste y documenta el comportamiento en noche oscura (`--no-field-stop`).
  - **Experimento extra recomendado (SFEL):** como en `585MC` el seeing de `2.7"` ocupa `~35.6 px` FWHM (muy sobremuestreada), prueba si reducir/agrupar adicionalmente (p. ej. binning `2×2` o `4×4` tras `bayerSum`, adaptando `rcog` y la escala al pasar a `raw` con `k = 2 * binning`) reduce drásticamente el tiempo por fotograma manteniendo el error por debajo del objetivo (`~1"`).
- **`RASA` (monocroma):**
  - Trabaja a resolución nativa para detección/centroide de satélite (es submuestreada `~1.4 px` FWHM; un binning `3×3` como el del plate solving diluye satélites tenues). Puedes medir igualmente el efecto del binning como técnica descartada/comparativa.

#### Etapa 3 — Estimación de fondo y ruido (comparar al menos 2–3 técnicas)
1. **Fondo y ruido global robusto:** mediana y `MAD_sigma = 1.4826 * mediana(|I - mediana|)` (sobre muestra o dentro de la máscara del diafragma en `585MC`, estilo [spot_measure.cpp](file:///s:/workspace/degoras-slr-autocenter/libs/dpot/sources/measure/spot_measure.cpp#L54-L60)).
2. **Fondo por rejilla de celdas (`BackgroundGrid`):** celdas de `128×128` px (o adaptadas al tamaño), mediana + MAD por celda con suelo mínimo de ruido (`>= 1.0`), replicando [background.cpp](file:///s:/workspace/degoras-slr-autocenter/libs/dpot/sources/detection/background.cpp#L42-L58). Importante si hay gradientes (Luna, viñeteo).
3. **Fondo local en anillo / paso alto:** mediana en anillo alrededor del candidato (`rcog+10 .. rcog+30` como `measureSpot`) o resta de media móvil (`boxMean`).

#### Etapa 4 — Detección de candidatos (`umbral kσ`) apoyándose en `dpot`
Prueba y compara:
1. **`detectStars`-like** ([star_detector.cpp](file:///s:/workspace/degoras-slr-autocenter/libs/dpot/sources/detection/star_detector.cpp#L41-L102)): máximos locales `>= bg + k*sigma` con al menos 2 de los 4 vecinos `> bg + 3*sigma`. Evalúa por qué funciona o falla en trazos alargados y en fuentes muy anchas de `585MC`.
2. **`findBlobs`-like** ([blobs.cpp](file:///s:/workspace/degoras-slr-autocenter/libs/dpot/sources/detection/blobs.cpp#L42-L92)): componentes conexas (4-conectadas u 8-conectadas) de píxeles `>= bg + k*sigma` con mínimo `minPixels` (prueba distintos `k`, p. ej. `2.5, 3.0, 3.5, 4.0, 5.0`, y `minPixels` adaptado a `RASA` vs `585MC`), extrayendo área, flujo, centroide de flujo, **elongación** (cociente de semiejes de segundos momentos) y **ángulo**.
3. **Pre-suavizado / filtro adaptado (solo para umbralizar):** prueba si aplicar un filtro gaussiano suave **después de detectar saturación en bruto** mejora los falsos negativos con satélites tenues (`SNR ~ 2.8–4.5`) sin disparar falsos positivos.

#### Etapa 5 — Comparativa de las 4 técnicas de centroide subpíxel
Para cada candidato detectado, implementa y mide frente a `ground_truth.json` (`error_px = hypot(x - x_gt, y - y_gt)` y `error_arcsec = error_px * escala`). Conviene registrar también `fwhm_px` (`~2.35482 * sigma_cog`) y `peak_adu` en bruto, ya que el núcleo final los usa para `TargetMetrics` y detección de emborronamiento (`Blur`, [contrato_salida.md](file:///s:/workspace/degoras-slr-autocenter/docs/diseno/contrato_salida.md#L64-L69) y [estados.md](file:///s:/workspace/degoras-slr-autocenter/docs/diseno/estados.md#L172)):
1. **Centroide por umbral `kσ`:** centro de gravedad directo de los píxeles de la componente conexa por encima de `bg + kσ` (o ventana `5×5` sobre el pico como `detectStars`).
2. **Centro de gravedad (`cog`, estilo `measureSpot`):** en ventana circular de radio `rcog` alrededor de la semilla, suma ponderada por `(I - bg)` de píxeles `>= 3σ`, recentrado una vez (2 pasadas), obteniendo `(cogX, cogY)` y `sigma` de segundos momentos ([spot_measure.cpp](file:///s:/workspace/degoras-slr-autocenter/libs/dpot/sources/measure/spot_measure.cpp#L97-L128)). Ajusta `rcog` según cámara/PSF (`RASA` vs `585MC`).
3. **Centroide en ventana gaussiana (`win` / XWIN, estilo `measureSpot`):** iterativo desde `cog`, ponderando por `exp(-r² / (2 * sigma²))` en radio `ceil(4 * sigma)` con actualización `ux += 2 * dx / sw` hasta convergencia ([spot_measure.cpp](file:///s:/workspace/degoras-slr-autocenter/libs/dpot/sources/measure/spot_measure.cpp#L129-L156)).
4. **Ajuste gaussiano 2D:** ajuste por mínimos cuadrados no lineales sobre parche local de una gaussiana 2D (isotrópica y/o elíptica rotada para trazos), midiendo si la ganancia de precisión justifica su coste computacional frente a `win` y `cog`.

> [!NOTE]
> Ten en cuenta las escalas al pasar píxeles a arcosegundos: en `generar_sinteticas.py` RASA usa `1.932 "/px` (como `dpot`), mientras que [contexto_proyecto.md](file:///s:/workspace/degoras-slr-autocenter/docs/contexto_proyecto.md#L18) fija `1.9325 "/px` y `585MC` usa `0.0758 "/px`. El objetivo del ROA es trabajar **al nivel del arcosegundo**.

#### Etapa 6 — Distinción satélite vs. estrella (elongación y movimiento)
Debes probar y documentar reglas de clasificación que resuelvan los dos regímenes de seguimiento y el rechazo de haz:
1. **Por elongación (intra-fotograma):**
   - **Montura siguiendo estrellas:** estrellas con `elongation ~ 1`, satélite rápido con `elongation > umbral`.
   - **Montura siguiendo al satélite:** satélite casi puntual (`elongation ~ 1`), mientras las estrellas de fondo dejan **trazos paralelos** con alta elongación y ángulo común (`angleDeg` agrupado).
   - **Rechazo de haz láser:**
     - En **RASA y sintéticas (`cone` / `line`)**, el haz aparece con elongación muy alta y longitud/área enorme o tocando borde/diafragma → descártalo como candidato a satélite.
     - **Matiz importante en `585MC` real:** en las pasadas reales del receptor (`STARLETTE`, `LAGEOS2`, ver [contexto_proyecto.md](file:///s:/workspace/degoras-slr-autocenter/docs/contexto_proyecto.md#L22-L44) §2–§3), el láser **no** es una línea fina, sino un **resplandor verde difuso** que entra por el borde del diafragma y solo se separa por canal verde (`G - k·(R+B)/2`, que `bayerSum` mezcla en gris). Documenta esta limitación en el informe y ten en cuenta que ese resplandor puede elevar el fondo local cerca del borde.
2. **Por movimiento (inter-fotograma):**
   - Asociar detecciones entre fotogramas consecutivos `t-1` y `t` usando un radio de asociación acorde a la escala de cada cámara (`5"` son `~2.6 px` en RASA frente a `~66 px` en 585MC nativa; [estados.md](file:///s:/workspace/degoras-slr-autocenter/docs/diseno/estados.md#L120-L157) §4.5–4.6).
   - Las estrellas de fondo comparten un **desplazamiento global común** `(dx_mediana, dy_mediana)` (cercano a 0 si la montura sigue estrellas, o igual al vector inverso de seguimiento si sigue al satélite).
   - El satélite presenta un **movimiento residual distinto** al del campo estelar (y consistente en dirección/velocidad entre fotogramas).
   - **Caso crítico `585MC`:** por su campo estrecho (`4.85' × 2.73'`), a menudo solo habrá **0 o 1 estrella** en escena; documenta explícitamente cómo decides el candidato cuando no hay suficientes estrellas de referencia para estimar el movimiento global.

---

### 1.4 Criterios de terminado (los 4 obligatorios de la issue)
Tu trabajo estará listo para revisión cuando cumplas **los cuatro**:
- [ ] **Error del centroide medido frente a la verdad sintética, por técnica y por cámara:** tabla con media, mediana, p95/RMS y máximo (en `px` y `arcsec`) para umbral `kσ`, `cog`, `win` y ajuste gaussiano en `RASA` y `585MC` (puntual, trazo, SNR bajo, saturación).
- [ ] **Falsos positivos y negativos medidos; coste por fotograma estimado:** tasa FP/FN en detección y en clasificación estrella vs. satélite (incluyendo series con `--satellite-snr 0`, con haz láser y series reales del 28/10); tiempo medio y p95 en `ms/fotograma` por etapa y resolución (anotando equipo y que es Python, estimando viabilidad frente a los `~100 ms/fotograma` objetivo en C++).
- [ ] **Saturación detectada en bruto, antes de filtrar:** verificación explícita (sobre todo en `585MC` antes de `bayerSum`) frente a `saturated_pixels` / `stars[].saturated` de `ground_truth.json` y en estrellas saturadas del 28/10.
- [ ] **Entradas en el registro de experimentos con la técnica elegida y las descartadas:** fichero(s) en `docs/experimentos/` siguiendo la plantilla.

---

### 1.5 Plantilla del registro de experimentos (`docs/experimentos/`)
La plantilla oficial está en la rama `origin/diseno/registro-experimentos` (`docs/experimentos/PLANTILLA.md`). Usa este esqueleto exacto al crear `docs/experimentos/AAAA-MM-DD_deteccion_satelite.md` (y si haces varios experimentos separados, sigue el mismo formato `AAAA-MM-DD_tema.md`):

```markdown
# <Título del experimento>
- **Fecha:** AAAA-MM-DD · **Autor:** <nombre> · **Issue:** #27 (Plan #14)
- **Pregunta:** <qué queremos saber>

## Técnica
<método probado>

## Parámetros
| Parámetro | Valor |
| --- | --- |

## Datos usados
<serie real (ruta, cámara, fecha) o sintética (generador y semilla)>

## Métrica
<cómo se mide>

## Resultado
| Caso | Valor |
| --- | --- |

## Coste por fotograma
<ms por fotograma; equipo; Python + librerías>

## Decisión
<elegida / descartada / pendiente, y por qué>

## Limitaciones
<qué no cubre>

## Cómo repetirlo
<comando o script>
```

---

## 2. QUÉ NO TIENES QUE HACER

1. **NO escribas código C++ ni modifiques `libs/core`, `libs/frame_source`, `libs/calibration` ni `apps/`.**
   El paso a C++ de la técnica elegida pertenece a la **Issue 20** (`#44`) en Fase 3.
2. **NO modifiques `libs/dpot/`.**
   Por requisito de [contexto_proyecto.md](file:///s:/workspace/degoras-slr-autocenter/docs/contexto_proyecto.md#L64) (§4), `dpot` se usa como referencia sin alterar su código.
3. **NO implementes el detector del haz láser.**
   Eso pertenece a la **Issue 15** (Javi). Aquí únicamente debes evitar que una traza láser genere un falso positivo de satélite si aparece en escena.
4. **NO implementes plate solving (`faster-astap`), WCS ni SuperNOVAS.**
   En modo satélite se trabaja **relativo al punto de referencia** ([contexto_proyecto.md](file:///s:/workspace/degoras-slr-autocenter/docs/contexto_proyecto.md#L81) §5).
5. **NO implementes la máquina de estados completa (`Searching`, `Tracking`, `Unstable`, `Lost`) ni la señal de montura.**
   Eso es de `core` (issues 18 y 20). Aquí solo necesitas asociar candidatos entre fotogramas consecutivos para clasificar por movimiento.
6. **NO construyas GUI en Qt ni lectura de vídeo AVI en este prototipo.**
   Solo scripts Python sobre secuencias PNG en `prototypes/python/`.
7. **NO modifiques `generar_sinteticas.py` ni su `ground_truth.json` salvo error bloqueante.**
   Mantén la PR centrada en la issue `#27` (regla de Fase 2: *«PR pequeñas, un tema por PR»*).
8. **NO subas al repositorio las series reales del 28/10 ni carpetas grandes generadas (`out/`, `images/`, `results/`).**
   En el repo solo van el/los script(s) de `prototypes/python/` y el/los `.md` de `docs/experimentos/` (las muestras pequeñas ya están en `tests/data/sinteticas/`).
9. **NO omitas las técnicas descartadas ni las pruebas en ambas cámaras (`RASA` y `585MC`).**
   Si falta el análisis de `585MC`, la saturación en bruto o los motivos de descarte, la PR no cumplirá los criterios de terminado.
10. **NO metas dependencias Python exóticas o difíciles de portar a C++ como técnica final sin justificarlo.**
    Usa `numpy` / `Pillow` (y si comparas `scipy`/`opencv-python` en ajuste gaussiano, deja documentado cómo se portaría o por qué se descarta frente a `win`/`cog`).

---

## 3. Checklist rápido antes de pedir revisión a Mireya y Juan

- [ ] Estás en la rama `issue-27-deteccion-satelite` actualizada respecto a `main` (sin arrastrar commits ajenos cuando `#26` se fusione).
- [ ] `git status` no incluye ficheros temporales en `out/`, `images/` ni datos pesados.
- [ ] El script en `prototypes/python/` tiene cabecera/comentario `PRUEBA` y enlace a su registro en `docs/experimentos/`.
- [ ] Se evaluaron las 4 técnicas de centroide (`kσ`, `cog`, `win`, ajuste gaussiano) y las técnicas de fondo en `RASA` y `585MC`.
- [ ] Se validó también con las series reales del 28/10 (estrellas) sin falsos positivos de satélite.
- [ ] La saturación se detecta en bruto antes de `bayerSum`/filtros.
- [ ] El documento en `docs/experimentos/` sigue `PLANTILLA.md` e incluye métricas, costes y decisión clara (qué se elige para la issue 20 y qué se descarta).
