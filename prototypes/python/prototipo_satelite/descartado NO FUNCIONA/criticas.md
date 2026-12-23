# Crítica de `prototipo_satelite.py` y `guia_issue_27.md` (Issue #27 / Plan #14)

Evaluación frente a los criterios de [plan-issues.md](../../docs/plan-issues.md) (Issue 14 / `#27`), [contexto_proyecto.md](../../docs/contexto_proyecto.md) (§2, §3, §5, §6), [prototypes/python/README.md](README.md), [2026-12-13_imagenes_sinteticas.md](../../docs/experimentos/2026-12-13_imagenes_sinteticas.md) y [data/porculeras/README.md](../../data/porculeras/README.md).

---

## 1. Crítica a `prototipo_satelite.py`

### A) Fallos funcionales graves (verificados ejecutándolo sobre `data/porculeras/`)

1. **Ceguera total ante satélites tenues y estrellas en trazo (0 % de recall de satélite):**
   - En `01_rasa_tenue_campo_denso_laser` (satélite SNR = 2.6): **`Satélite: TP=0, TN=0, FP=12, FN=12`**. Falla en los 12 fotogramas y marca 12 falsos positivos.
   - En `02_rasa_seguimiento_estrellas_trazo` (80 estrellas en trazo de 22 px): **`Detección: TP=10, FP=60, FN=1205`** y **`Satélite: TP=0, FP=10, FN=15`**.
   - **Causa:** el umbral por defecto (`k=3.5`, `min_pixels=4`, `suavizado=0.0`) es incapaz de capturar fuentes puntuales submuestreadas de SNR ~2.6 en RASA, y en trazos largos el flujo se reparte a lo largo de ~22 px bajando por debajo de `3.5σ` o fragmentándose en trozos.

2. **Tasa inaceptable de falsos positivos cuando NO hay satélite:**
   - En `04_rasa_sin_satelite_control_fp` (`--satellite-snr 0`): **`Satélite: TN=1, FP=9`**. Marca un satélite inexistente en **9 de 10 fotogramas**.
   - **Causa:** `clasificar_frame()` asume que casi siempre hay un satélite en escena: si hay `>= 3` emparejamientos y cualquier blob tiene un residuo `> umbral_mov` (por fragmentación de un trazo o ruido), lo asciende a `"satelite"` sin exigir coherencia temporal ni trayectoria consistente en varios frames. Y si falla en el frame 0 o 1, `historial_satelite` guarda esa detección falsa y `_predecir_posicion()` arrastra el error el resto de la serie.

3. **Fallo en la detección de saturación local en estrellas emparejadas:**
   - En `01_rasa_tenue_campo_denso_laser` y `02_rasa_seguimiento_estrellas_trazo`, aunque la saturación global cuadra (`12/12` y `15/15` exactos), la saturación local de estrellas da **`TP=0, FN=12`** (en `01`) y **`TP=0, FN=9`** (en `02`). No detecta ni una sola vez que la estrella saturada está saturada en `cand.saturated`.

4. **Caso `585MC` con 0 o 1 estrella sin resolver:**
   - En `clasificar_frame()`, si `len(emparejamientos) < 2` (frecuente en `585MC` por su campo de `4.85' × 2.73'`), no hay historial previo (`pred is None`) y hay menos de 3 candidatos válidos, devuelve `None` sistemáticamente. Nunca detectará un satélite solitario entrando en el campo del receptor.

5. **`gauss2d` mal implementado, inestable y lentísimo:**
   - `_gauss_newton_isotropica()` solo ajusta una gaussiana **isotrópica** (inservible para trazos alargados), usa un `lam = 1e-2` fijo en lugar de Levenberg-Marquardt adaptativo y **no comprueba si el paso reduce el error residual** antes de aceptarlo.
   - Resultado medido en `01`: `gauss2d` obtiene **`p95 = 1.494 px (2.887")` y `máx = 5.988 px`**, mucho peor que `umbral` (`p95 = 0.208 px`) y `cog` (`p95 = 0.255 px`). En `06` (`585MC`) llega a **`máx = 19.016 px`**.
   - Dispara el coste en `01` a **`centroides_ms = 108.98 ms/frame`** y **`total_ms = 160.37 ms/frame` (p95 = `194.60 ms`)**, muy por encima del objetivo de `~100 ms/frame`.

6. **Debilidades algorítmicas en fondo, preprocesado y filtrado de haz:**
   - `fondo_rejilla_celdas()` genera un mapa de fondo escalonado por bloques de `128×128` sin interpolación bilineal entre celdas (a diferencia de `dpot::detection::BackgroundGrid`), creando saltos artificiales en los bordes de celda.
   - `bayer_sum_2x2()` mezcla `R+G1+G2+B` en gris: en `585MC` real, donde el láser es un **resplandor verde difuso** desde el borde del diafragma (`contexto_proyecto.md` §3), destruye la posibilidad de aislarlo por canal verde y `filtrar_haz_laser()` (pensado para blobs con forma de línea/cono) no lo filtra.
   - `detectar_blobs()` implementa un BFS en Python puro con listas y `bytearray` que penaliza el rendimiento innecesariamente cuando el proyecto permite OpenCV en Python (`contexto_proyecto.md` §5).

### B) Problemas de diseño, mantenibilidad y cumplimiento de normas del repo

1. **Comentarios inapropiados para un repositorio revisado por el equipo y el ROA:**
   - Línea 21: `#Que cojoncillos es esta clase:`
   - Línea 134: `raise ValueError(f"¿¿Tienes retraso o por que metes un factor = {factor}...")`
   - Línea 173: `#... la tapa pocha de la camara 585...`
   - Línea 59: `def leerPngAPelo(ruta: Path)`
2. **Enlace de experimento roto y código muerto:**
   - El docstring enlaza a `docs/experimentos/AAAA-MM-DD_deteccion_satelite.md`, que **no existe** (incumple `prototypes/python/README.md`).
   - `fondo_local_anillo()` está implementado pero **no se llama en ninguna parte** ni es seleccionable por CLI.
3. **Ignora los `.PNG.txt` de ASICap:**
   - `cargarSecuencia()` no lee los `.PNG.txt` ni `frame_times.csv`. En series reales del 28/10, si se omite `--camera`, asume `RASA` por defecto aunque sea una serie de `585MC`, y no registra cambios de ganancia/exposición por fotograma.
4. **Tabla de tiempos incoherente y sin validación real:**
   - `total_ms` incluye `leerPngAPelo()`, pero no se reporta `lectura_ms`, por lo que la suma de etapas no coincide con `total_ms` (en `01`: ~149.4 ms sumados frente a `160.37 ms` totales).
   - Sin `ground_truth.json` (series reales del 28/10), el script **no calcula ninguna métrica de estabilidad de centroide, FWHM vs `2.7"` ni resumen de falsos positivos por secuencia**.
   - Mezcla de `camelCase` (`cargarSecuencia`, `rutaJson`, `leerPngAPelo`) y `snake_case` en todo el archivo.

---

## 2. Crítica a `guia_issue_27.md`

1. **No debería estar dentro del repositorio:**
   - `guia_issue_27.md` es una lista de tareas personales / prompt de trabajo (*"QUÉ TIENES QUE HACER"*, *"Estás en la rama..."*, *"Antes de abrir la Pull Request..."*), no un documento técnico ni un prototipo. Tenerlo en `prototypes/python/` ensucia el historial y contradice la regla de mantener PR pequeñas y centradas en los entregables reales.

2. **Fija criterios cualitativos sin umbrales de aceptación objetivos:**
   - Pide tablas de error, FP/FN y tiempos, pero **no exige ningún umbral mínimo de éxito** (por ejemplo: error `< 1"` como pide el ROA, tasa de FP en control sin satélite `<= X%`, recall mínimo en SNR ~3). Consecuencia directa: un prototipo como `prototipo_satelite.py`, que tiene **0 % de acierto de satélite en `01` y `02` y 90 % de FP en `04`**, cumple formalmente con "imprimir las tablas" aunque el algoritmo no funcione.

3. **Desalienta usar OpenCV/SciPy en Python sin motivo válido:**
   - En §2 punto 10 restringe de facto a `numpy` / `Pillow` y trata `opencv-python` / `scipy` como algo a evitar o justificar, cuando `contexto_proyecto.md` §5 autoriza explícitamente **"Python + OpenCV permitido para experimentos"**. Esa restricción empujó a escribir un BFS y un Gauss-Newton en Python puro que distorsionan por completo las mediciones de coste por fotograma.

4. **Deja un vacío en el caso crítico de `585MC` y en la evaluación de trazos:**
   - Menciona el *"caso crítico 585MC con 0 o 1 estrella"*, pero **no define ni exige qué criterio debe aplicarse** cuando solo hay 1 objeto en escena y `len(emparejamientos) < 2`.
   - Tampoco advierte cómo evaluar el matching contra `ground_truth.json` cuando hay **trazos largos** (`--star-trail-px`): con un radio de matching basado en `fwhm_gt` (`4.0 px` en RASA), cualquier trazo de `14–22 px` que se fragmente o cuyo pico no coincida con el punto medio se contabiliza a la vez como FP y FN.

5. **Referencia a una plantilla inexistente en la rama y falta de métricas para datos reales:**
   - En §1.5 remite a `origin/diseno/registro-experimentos` (`docs/experimentos/PLANTILLA.md`), un fichero que **no existe en la rama actual** ni en `docs/experimentos/`.
   - En §1.2.B pide validar *"precisión/estabilidad de los centroides sobre estrellas reales"* en las series del 28/10, pero **no especifica qué métrica concreta medir** al no haber `ground_truth.json` (dispersión de distancias entre parejas de estrellas entre frames, FWHM mediano frente a `2.7"`, etc.).
