# Generador de imágenes sintéticas de posición conocida
- **Fecha:** 2026-12-13 · **Autor:** Ramón · **Issue:** #26 (Plan #13)
- **Pregunta:** ¿Podemos generar series sintéticas deterministas con formato ASICap (`.PNG` + `.PNG.txt`) y verdad terreno (`ground_truth.json`) que reproduzcan la escala, muestreo FWHM, mosaico Bayer RGGB, diafragma de campo, ruido, saturación y traza del haz de las cámaras RASA-8 (ASI2600MM Pro) y SFEL-RX600 (ASI585MC Pro)?

## Técnica
Script en Python (`prototypes/python/generar_sinteticas.py`, marcado PRUEBA) con `numpy` y `Pillow`:
- Perfiles físicos por cámara (`1.932 "/px` mono en RASA; `0.0758 "/px` RGGB con diafragma circular en 585MC).
- Fuentes gaussianas 2D puntuales o en trazo lineal con conservación de flujo integrado.
- Haz láser cónico en perspectiva (`cone`) por defecto en RASA y segmento rectilíneo (`line`) por defecto en 585MC, recortado contra el círculo del diafragma (`clip_ray_to_field_stop`) cuando está activo para que la verdad terreno coincida con la traza visible.
- Ruido de fondo total $\sigma_{\text{fondo}} = \sqrt{\text{bg\_level} + \sigma_{\text{lectura}}^2}$ (Poisson + gaussiano de lectura) y cuantización RAW8 (`0..255`).
- Nombres de salida compatibles con `PngSequenceSource`: `<prefijo>_NNNN.PNG` y `<prefijo>_NNNN.PNG.txt` (por defecto `2026-10-28-1924_4-CapObj_NNNN.PNG`).

## Parámetros
| Parámetro | Valor (muestra RASA) | Valor (muestra 585MC) |
| --- | --- | --- |
| `--camera` | `RASA` | `585MC` |
| `--width` × `--height` | `512 × 512` | `512 × 512` |
| `--num-frames` | `5` | `5` |
| `--seeing` | `2.7"` (`1.40 px` FWHM) | `2.7"` (`35.62 px` FWHM) |
| `--sky-bg` | `12.0` ADU ($\sigma_{\text{fondo}} = 4.272$ ADU) | `45.0` ADU ($\sigma_{\text{fondo}} = 7.1589$ ADU) |
| `--satellite-snr` | `4.5` | `4.5` |
| `--laser-beam` / `--laser-snr` | Activo / `45.0` (`cone`) | Activo / `80.0` (`peak_snr = 20.0`, `line`, `--beam-prob 0.6`) |
| `--saturate` | Activo (`id=0`) | Activo (`id=0`) |
| `--seed` | `42` | `7` |
| `--prefix` | `2026-10-28-1924_4-CapObj` | `2026-10-28-1924_4-CapObj` |

## Datos usados
- Parámetros físicos y cabeceras de referencia de `docs/contexto_proyecto.md` (§2 y §3) y `tests/data/asicap/`.
- Series pequeñas de validación generadas en `tests/data/sinteticas/rasa_muestra/` y `tests/data/sinteticas/585mc_muestra/`.

## Métrica
- Reproducibilidad byte a byte (comparación de hashes SHA-256 entre ejecuciones independientes con la misma semilla).
- Coherencia geométrica de la verdad terreno (`ground_truth.json`): todos los extremos del haz en `585MC` con diafragma activo dentro de `dist <= radius`, y `null` si queda fuera.
- Compatibilidad de nombres con el patrón `AAAA-MM-DD-HHMM_d-CapObj_NNNN.PNG` + `.PNG.txt` de `PngSequenceSource`.

## Resultado
| Caso | Resultado observado |
| --- | --- |
| Reproducibilidad `585MC` (`seed=7`, `512×512`) | Idéntico byte a byte (`SHA-256` coincidente en los 11 ficheros) |
| Recorte del haz al diafragma (`585MC`) | Todos los extremos visibles quedan dentro de `radius = 176.13 px` (`512×512`) y `275.2 px` (`800×600`); haces fuera del círculo dan `null` |
| Tamaño de muestras en `tests/data/sinteticas/` | `22` ficheros en total (`~1.69 MB` sumando `rasa_muestra` y `585mc_muestra`) |

## Coste por fotograma
~91.5 ms/fotograma en `RASA` (`457.6 ms` para 5 fotogramas `512×512`, incluyendo arranque de Python y escritura PNG) y ~82.1 ms/fotograma en `585MC` (`410.3 ms` para 5 fotogramas `512×512`) en Windows (Python 3.12 + NumPy + Pillow).

## Decisión
Elegido como generador sintético de referencia para prototipos de detección/centroide (#14) y detección del haz (#15). Queda listo en `prototypes/python/` y con muestras reproducibles en `tests/data/sinteticas/`.

## Limitaciones
- Es un modelo sintético simplificado (PSF gaussiana, fondo uniforme dentro del diafragma y trazo rectilíneo/cónico idealizado); no sustituye a las series reales con nubes, aberraciones ópticas o variaciones de ganancia entre fotogramas.
- En el cálculo de `sat_amp`, el parámetro `--satellite-snr` representa la SNR pico nominal antes del reparto de flujo por trazo intra-fotograma (`0.5 * vel`).
- La compatibilidad con `PngSequenceSource` se verificó frente al patrón de nombre implementado en `feat/issue-11-png-sequence`, no ejecutando el binario C++ en esta rama.

## Cómo repetirlo
```powershell
python prototypes/python/generar_sinteticas.py --camera RASA --num-frames 5 --width 512 --height 512 --laser-beam --saturate --seed 42 --out-dir tests/data/sinteticas/rasa_muestra
python prototypes/python/generar_sinteticas.py --camera 585MC --num-frames 5 --width 512 --height 512 --laser-beam --laser-snr 80 --beam-prob 0.6 --saturate --seed 7 --out-dir tests/data/sinteticas/585mc_muestra
```
