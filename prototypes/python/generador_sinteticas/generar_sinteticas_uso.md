# Guía de uso de `generar_sinteticas.py`

> Script de **PRUEBA** (Issue #26 / Plan #13 · registro en [2026-12-13_imagenes_sinteticas.md](../../docs/experimentos/2026-12-13_imagenes_sinteticas.md)). Genera series sintéticas de fotogramas PNG en RAW8, sus metadatos `.PNG.txt` estilo ASICap y un fichero `ground_truth.json` con la posición exacta de cada objeto para validar prototipos de detección, centroide y haz láser.

## 1. Requisitos e invocación básica

- **Python 3** con `numpy` y `Pillow` (`PIL`).
- Ejecución desde la raíz del repositorio (`degoras-slr-autocenter`):

```powershell
python prototypes/python/generar_sinteticas.py --camera RASA --out-dir tests/data/sinteticas/ejemplo
```

Solo `--camera` y `--out-dir` son obligatorios. Con la misma `--seed` y los mismos argumentos, la salida es **determinista y reproducible** byte a byte.

---

## 2. Perfiles de cámara (`--camera`)

Los valores físicos proceden de [contexto_proyecto.md](file:///s:/workspace/degoras-slr-autocenter/docs/contexto_proyecto.md) (§2 y §3):

| Parámetro | `RASA` | `585MC` |
|---|---|---|
| Telescopio | RASA-8 (apuntador) | SFEL-RX600 (receptor) |
| Cabecera `.txt` | `ZWO ASI2600MM Pro` | `ZWO ASI585MC Pro` |
| Resolución nativa | `6248 × 4176` | `3840 × 2160` |
| Escala | `1.932 "/px` | `0.0758 "/px` |
| FWHM por defecto (`2.7"`) | `~1.40 px` (submuestreada) | `~35.62 px` (sobremuestreada) |
| Formato / Bayer | Monocroma (`NONE`) | Mosaico `RGGB` en bruto (`RAW8`) |
| `Flip` en `.txt` | `Horizon` | `None` |
| `Brightness` (nivel oscuro) | `1` | `3` |
| Fondo de cielo por defecto (`--sky-bg`) | `12.0` ADU | `45.0` ADU |
| Ruido de lectura | `2.5` ADU | `2.5` ADU |
| Estrellas por defecto (`--num-stars`) | `40` | `1` |
| Estilo de haz por defecto (`--beam-style`) | `cone` (penacho cónico) | `line` (traza rectilínea) |
| Factor de ganancia láser | `1.0` | `0.25` |

---

## 3. Referencia completa de opciones CLI

### 3.1 Cámara, serie y geometría

| Opción | Tipo / Defecto | Qué hace |
|---|---|---|
| `--camera {RASA,585MC}` | Obligatoria | Selecciona el perfil físico y de cabecera ASICap. |
| `--out-dir RUTA` | Obligatoria | Carpeta donde se escriben `<prefijo>_NNNN.PNG`, `<prefijo>_NNNN.PNG.txt` y `ground_truth.json` (se crea si no existe). |
| `--prefix STR` | `str`, `2026-10-28-1924_4-CapObj` | Prefijo ASICap (`AAAA-MM-DD-HHMM_d-CapObj`) para que `PngSequenceSource` reconozca la serie. |
| `--num-frames N` | `int`, `10` | Número de fotogramas de la serie (`0000` a `N-1`). |
| `--width W` | `int`, nativa | Ancho en píxeles. Útil reducirlo (p. ej. `512` u `800`) para series rápidas de test. |
| `--height H` | `int`, nativa | Alto en píxeles. |
| `--seed S` | `int`, `42` | Semilla fija del generador aleatorio `numpy.random.default_rng(S)`. Cambia estrellas, ángulos, posición inicial del satélite/haz, jitter y ruido. |

### 3.2 Atmósfera, fondo y óptica

| Opción | Tipo / Defecto | Qué hace |
|---|---|---|
| `--seeing ARCSEC` | `float`, `2.7` | Seeing atmosférico en segundos de arco. Calcula $\text{FWHM}_{\text{px}} = \text{seeing} / \text{escala}$. |
| `--fwhm PX` | `float`, `None` | Fija el FWHM directamente en píxeles, ignorando `--seeing`. |
| `--sky-bg ADU` | `float`, perfil | Nivel medio del cielo en ADU (`12.0` en `RASA`, `45.0` en `585MC`). En `585MC` modela el cielo iluminado dentro del diafragma (con balance `R/G/B` realista); valores bajos (`2.0–5.0`) simulan noche cerrada. |
| `--no-field-stop` | Flag (`False`) | Solo afecta a `585MC`. Desactiva el círculo iluminado del diafragma de campo y rellena todo el sensor con el cielo (útil para simular campos nocturnos oscuros donde el borde no se distingue). |

### 3.3 Estrellas y saturación

| Opción | Tipo / Defecto | Qué hace |
|---|---|---|
| `--num-stars N` | `int`, perfil | Número de estrellas del campo (`40` por defecto en `RASA`, `1` en `585MC`). En `585MC` con diafragma activo se distribuyen dentro del círculo iluminado. |
| `--star-trail-px L` | `float`, `0.0` | Longitud del trazo estelar durante la exposición en píxeles. `0` produce estrellas puntuales; `> 0` simula seguimiento del telescopio sobre un satélite rápido. |
| `--star-trail-angle DEG` | `float`, aleatoria | Dirección del trazo estelar en grados (`0` = `+x` derecha, `90` = `+y` abajo). Si se omite, se sortea con `--seed`. |
| `--saturate` | Flag (`False`) | Fuerza la saturación en RAW8 (`255` ADU) de la estrella `id=0` fijando su amplitud a `255 * 1.4 = 357 ADU` antes del recorte. Permite probar detección y marcado de saturación sin sesgar el resto de estrellas. |

### 3.4 Satélite

| Opción | Tipo / Defecto | Qué hace |
|---|---|---|
| `--satellite-snr SNR` | `float`, `4.5` | Relación señal/ruido pico nominal del satélite respecto al ruido total de fondo ($\sigma_{\text{fondo}} = \sqrt{\text{fondo} + \sigma_{\text{lectura}}^2}$, con `amplitud = SNR * σ_fondo`). Pon `0` para generar escenas **sin satélite** (control de falsos positivos). |
| `--satellite-pos X Y` | `float float`, aleatoria | Posición inicial del satélite en el fotograma `0` (en píxeles). Si se omite, se sortea dentro de la zona útil central (o dentro del diafragma en `585MC`). |
| `--satellite-vel VX VY` | `float float`, `2.0 -1.0` | Desplazamiento en píxeles por fotograma. También genera un trazo intra-fotograma de longitud `0.5 * (VX, VY)` simulando la fracción de exposición respecto al periodo entre fotogramas. |

### 3.5 Haz láser

| Opción | Tipo / Defecto | Qué hace |
|---|---|---|
| `--laser-beam` | Flag (`False`) | Activa la generación de la traza láser. Sin este flag no hay haz en la serie. |
| `--beam-style {auto,cone,line}` | `str`, `auto` | `cone`: penacho cónico en perspectiva (realista en `RASA`). `line`: segmento rectilíneo de grosor constante (realista en `585MC`). `auto` elige `cone` para `RASA` y `line` para `585MC`. |
| `--laser-snr SNR` | `float`, `45.0` | SNR de referencia del haz en la punta respecto al ruido total de fondo $\sigma_{\text{fondo}}$ (en `585MC` se multiplica por `laser_gain_factor = 0.25` porque es mucho más tenue, y en `ground_truth.json` se guarda el `peak_snr` efectivo). |
| `--beam-tip X Y` | `float float`, aleatoria | Coordenadas base `(X, Y)` de la punta del haz en píxeles. Si se omite, varía según `--seed`. |
| `--beam-angle DEG` | `float`, aleatoria | Dirección del eje desde la punta hacia el borde de entrada (`0` = derecha, `90` = abajo, `180` = izquierda, `270` = arriba). |
| `--beam-spread S` | `float`, `0.24` | Solo en `cone`. Tasa de apertura angular $\mathrm{d}\sigma/\mathrm{d}s$. Con `0.24`, el ancho FWHM crece ~`0.57` px por cada píxel desde la punta (valor medido en `LAGEOS2` real: ~`0.60`). |
| `--beam-jitter PX` | `float`, `1.5` | Desviación típica (en px) del temblor atmosférico/montura de la punta entre fotogramas (y ±`0.35°` en ángulo). Usa `0` para mantener el haz inmóvil. |
| `--beam-prob P` | `float`, `1.0` | Probabilidad `[0..1]` de que el láser aparezca en cada fotograma. Valores como `0.6` sirven para comprobar que el detector de la Issue #15 no da falsos positivos cuando el haz se apaga. |

---

## 4. Ficheros generados

En `--out-dir` se crean:
1. **`<prefijo>_0000.PNG`, `<prefijo>_0001.PNG`, ...** (por defecto `2026-10-28-1924_4-CapObj_NNNN.PNG`): imágenes en escala de grises de 8 bits (`mode="L"`, `0..255`). En `585MC` contienen el **mosaico Bayer RGGB sin interpolar** (tal como guarda ASICap con `Raw Format = ON`).
2. **`<prefijo>_0000.PNG.txt`, `<prefijo>_0001.PNG.txt`, ...**: ajustes de captura imitando los `.PNG.txt` de ASICap para que `PngSequenceSource` (`frame_source`, Issue #10/#11) pueda reconocer la serie, identificar cámara, formato, `Flip`, `StartX/StartY` y `Capture Area Size` (actualizado con `width * height`).
3. **`ground_truth.json`**: verdad terreno por serie y por fotograma:
   - Metadatos globales: `camera`, `model_header`, `bayer`, `scale_arcsec_px`, `seeing_arcsec`, `fwhm_px`, `sky_bg_adu`, `bg_noise_adu`, `field_stop` (`{cx, cy, radius}` o `null`), `seed`, `prefix`, `width`, `height`, `bit_depth`.
   - Por fotograma (`frames[i]`): `frame`, `file`, `saturated_pixels`, `satellite` (`{x, y, snr}` o `null`), `laser_beam` (`{style, tip_x, tip_y, base_x, base_y, x1, y1, x2, y2, angle_deg, ...}` o `null`; en `585MC` con diafragma activo sus extremos quedan recortados al círculo iluminado para coincidir con la traza visible en el PNG), `stars` (`[{id, x, y, saturated}, ...]`).

---

## 5. Recetas recomendadas por caso de prueba

### Caso A: Muestra rápida RASA para tests unitarios (`tests/data/`)
Estrellas puntuales submuestreadas (`~1.4 px` FWHM), una estrella saturada, satélite tenue y haz láser cónico:
```powershell
python prototypes/python/generar_sinteticas.py --camera RASA --num-frames 5 --width 512 --height 512 --laser-beam --saturate --seed 42 --out-dir tests/data/sinteticas/rasa_muestra
```

### Caso B: Simulación realista tipo `LAGEOS2` en RASA a resolución nativa (6248×4176)
Reproduce la escala y geometría real observada en las capturas de `Celestron/CapObj/LAGEOS2`:
```powershell
python prototypes/python/generar_sinteticas.py --camera RASA --num-frames 5 --laser-beam --beam-tip 3075 2130 --beam-angle 91 --laser-snr 70 --saturate --seed 101 --out-dir out/rasa_lageos_nativo
```

### Caso C: Validación de detección y centroide de satélite con estrellas en trazo (Issue #14)
La montura sigue al satélite, por lo que las estrellas de fondo dejan trazos y el satélite se mueve lentamente respecto al centro:
```powershell
python prototypes/python/generar_sinteticas.py --camera RASA --num-frames 15 --width 1024 --height 1024 --star-trail-px 14 --satellite-snr 4.0 --satellite-vel 0.8 -0.4 --seed 15 --out-dir out/sat_trazos
```

### Caso D: Prueba de falsos negativos / falsos positivos del satélite (`--satellite-snr` límite y sin satélite)
```powershell
python prototypes/python/generar_sinteticas.py --camera RASA --num-frames 10 --width 512 --height 512 --satellite-snr 2.8 --seed 71 --out-dir out/sat_muy_tenue
python prototypes/python/generar_sinteticas.py --camera RASA --num-frames 10 --width 512 --height 512 --satellite-snr 0 --laser-beam --seed 72 --out-dir out/sin_satelite
```

### Caso E: Prueba del detector de haz verde (`greenExcess`) en la `585MC` (Issue #15)
Incluye diafragma de campo con balance de cielo RGGB (`k ≈ 0.79`), 1 estrella sobremuestreada (`~36 px` FWHM), satélite y láser intermitente (`--beam-prob 0.6`):
```powershell
python prototypes/python/generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 80 --beam-prob 0.6 --seed 7 --out-dir out/585mc_haz
```

### Caso F: Noche oscura en `585MC` sin diafragma visible y estrella saturada (Issue #14 / `dpot_spot`)
```powershell
python prototypes/python/generar_sinteticas.py --camera 585MC --num-frames 8 --width 800 --height 600 --sky-bg 3.0 --no-field-stop --saturate --satellite-snr 0 --seed 12 --out-dir out/585mc_noche
```

### Caso G: Variar solo la geometría del haz entre series con distintas semillas
Al omitir `--beam-tip` y `--beam-angle`, basta cambiar `--seed` para generar bancos de prueba diversos:
```powershell
python prototypes/python/generar_sinteticas.py --camera RASA --num-frames 5 --width 512 --height 512 --laser-beam --seed 10 --out-dir out/haz_a
python prototypes/python/generar_sinteticas.py --camera RASA --num-frames 5 --width 512 --height 512 --laser-beam --seed 20 --out-dir out/haz_b
```
