# Experimento: detección de la traza láser (issue 15)

- **Fecha:** 2026-12-13 · **Autor:** Javier Olvera Calderón · **Issue:** 15 (#28)
- **Dependencia:** issue 13 (#26, generador de imágenes sintéticas)
- **Pregunta:** ¿Detecta el algoritmo la traza láser verde en series sintéticas de la ASI585MC (mosaico RGGB) y de la ASI2600MM (monocroma), con qué error de localización y de orientación, con qué tasa de falsos positivos y falsos negativos, y a qué coste por fotograma? ¿Mejora el mapa greenExcess de dpot al método propio?

## Técnica

Se usan tres bancos de series sintéticas, uno por nivel de SNR del haz (25, 45 y 80), generados con `generar_sinteticas.py` y ejecutados con `test.py`:

- **Detector propio (`deteccion_haz.py`):**
  - 585MC: exceso de verde respecto al blanco y al cielo, realce y comprobación de intensidad mínima.
  - RASA: imagen gris reducida menos la mediana del cielo, sin realce.
  - Después, en ambos casos: agrupación más grande, extremos y punta por brillo alrededor de cada extremo.
- **Mapa greenExcess (`deteccion_haz_greenExcess_dpot.py`), solo 585MC:** reimplementación en Python de la cabecera `green_excess.h`, con los mismos parámetros de realce que el detector propio:
  1. separación de planos R, G y B;
  2. k = mediana(G) / mediana((R + B) / 2) dentro del diafragma;
  3. mapa = G − k · (R + B) / 2;
  4. fuera del diafragma, mediana del campo; la estrella principal no se tapa (el detector no conoce su posición);
  5. resta de media 61 × 61 y suavizado 15 × 15.

Criterio de acierto (igual en todos los casos, definido en `test.py`):

- **Cono (RASA):** punta a 30 px o menos de la punta real (criterio actualizado con confirmación del ROA el 16/12). La distancia del inicio y la cobertura del segmento se mantienen solo como métricas informativas.
- **Segmento (585MC):** extremos sin orden; precisión de 30 px o menos respecto al segmento real; cobertura de al menos el 50 %.

## Parámetros

| Parámetro | Valor (585MC) | Valor (RASA) |
| --- | --- | --- |
| `--camera` | `585MC` | `RASA` |
| `--width` × `--height` | `800 × 600` | `800 × 600` |
| `--num-frames` | `10` (`3` en la serie completa) | `10` (`3` en la serie completa) |
| `--seeing` | `2.7"` (`35.62 px` FWHM) | `2.7"` (`1.40 px` FWHM) |
| `--laser-beam` | Activo, `--beam-style line` | Activo, `--beam-style cone` |
| `--laser-snr` | `25`, `45`, `80` | `25`, `45`, `80` |
| Amplitud pico efectiva del haz | `15,6`, `28,1`, `50,0` ADU (`× 0,25` de ganancia) | `62,5`, `112,5`, `200,0` ADU |
| `--beam-prob` | `0.6` (intermitente), `1.0` (haz base) | `0.6` (intermitente), `1.0` (haz base) |
| `--saturate` | Activo en `estrella_saturada` | Activo en `estrella_saturada` |
| Parámetros del detector | `PARAMETROS_DEFECTO` de `deteccion_haz.py` | `PARAMETROS_DEFECTO` de `deteccion_haz.py` |
| Tolerancia / cobertura mínima | `30 px` / `50 %` | `30 px` / `50 %` |

## Datos usados

- Bancos: `pruebas/snr25`, `pruebas/snr45` y `pruebas/snr80`, con series `sin_haz`, `haz_base`, `intermitente`, `linea`, `estrella_saturada`, `noche_oscura` y `completa` para 585MC, y `sin_haz`, `haz_base`, `intermitente`, `estrella_saturada` y `completa` para RASA.
- Semillas usadas (generadas con `generar_bateria`): 585MC 1, 2, 7, 8, 9, 10 y 11; RASA 101, 102, 104, 109 y 111. El plan original proponía 201 a 203; no se usaron.
- Tamaño de cada banco: 106 fotogramas (63 de 585MC y 43 de RASA).

## Métrica

- **Tasa de falsos positivos:** fotogramas sin haz en los que el detector responde con un haz, sobre el total sin haz.
- **Tasa de falsos negativos:** fotogramas con haz en los que el detector no responde, sobre el total con haz.
- **Tasa de detección:** fotogramas con haz en los que el detector responde (con independencia de la posición), sobre el total con haz.
- **Error de localización de la punta (px):** distancia entre la punta detectada y la punta real; en 585MC se toma la asignación de extremos de menor error.
- **Nota sobre la 585MC (criterio de acierto frente a error de punta):** El criterio de acierto mide la distancia perpendicular de cada extremo detectado al **segmento/recta real** del haz (≤ 30 px) y la cobertura (≥ 50 %), mientras que la métrica «error de punta» de la tabla mide la distancia euclídea al **extremo real** del haz. Por eso un fotograma puede dar un 100 % de acierto aunque el máximo de error de punta alcance ~106 px: el detector cae sobre la línea del haz, pero se queda más corto o más largo respecto al extremo exacto.
- **Error angular (°):** ángulo entre la recta real (punta a extremo) y la detectada (punta a inicio), sin sentido, de 0° a 90°.
- **Coste por fotograma (ms):** tiempo de cargar el PNG, detectar y comparar con la verdad.

Se dan media, mediana y máximo. Para la mediana se usan todos los fotogramas medidos.

## Resultado

### Tabla 1: 585MC por nivel de SNR (detector propio)

| SNR | Fotogramas (con / sin haz) | Falsos positivos | Falsos negativos | Detección | Error de punta: media / mediana / máx (px) | Error angular: media / mediana / máx (°) |
| --- | --- | --- | --- | --- | --- | --- |
| 25 | 50 / 13 | 0/13 (0 %) | 0/50 (0 %) | 100 % | 22,58 / 19,72 / 106,82 | 1,18 / 0,99 / 3,99 |
| 45 | 51 / 12 | 0/12 (0 %) | 0/51 (0 %) | 100 % | 23,93 / 23,94 / 106,82 | 1,49 / 1,36 / 4,39 |
| 80 | 50 / 13 | 0/13 (0 %) | 0/50 (0 %) | 100 % | 24,08 / 24,53 / 105,19 | 1,93 / 2,07 / 4,35 |

### Tabla 2: RASA por nivel de SNR (detector propio)

| SNR | Fotogramas (con / sin haz) | Falsos positivos | Falsos negativos | Detección | Punta ≤ 30 px | Error de punta: media / mediana / máx (px) | Error angular: media / mediana / máx (°) |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 25 | 28 / 15 | 0/15 (0 %) | 0/28 (0 %) | 100 % | 23/28 (82,1 %) | 26,70 / 5,32 / 166,34 | 4,91 / 5,11 / 8,65 |
| 45 | 28 / 15 | 0/15 (0 %) | 0/28 (0 %) | 100 % | 25/28 (89,3 %) | 17,43 / 5,20 / 118,73 | 4,97 / 5,02 / 8,81 |
| 80 | 29 / 14 | 0/14 (0 %) | 0/29 (0 %) | 100 % | 28/29 (96,6 %) | 9,65 / 5,21 / 122,78 | 3,97 / 4,23 / 7,10 |

### Tabla 3: 585MC con SNR 45, detector propio frente a greenExcess

| Método | Falsos positivos | Falsos negativos | Detección | Error de punta: media / mediana / máx (px) | Error angular: media / mediana / máx (°) | Coste medio / mediana (ms) |
| --- | --- | --- | --- | --- | --- | --- |
| Detector propio | 0/12 | 0/51 (0 %) | 100 % (51/51) | 23,93 / 23,94 / 106,82 | 1,49 / 1,36 / 4,39 | 111,8 / 62,2 |
| greenExcess (dpot, reimplementación) | 0/12 | 3/51 (5,9 %) | 94,1 % (48/51) | 25,09 / 20,26 / 65,20 | 4,13 / 1,08 / 18,31 | 112,1 / 67,7 |

La RASA no usa greenExcess. Con el mismo SNR 45, el resultado de la RASA es idéntico en ambas ejecuciones, lo que confirma que el cambio afecta solo a la 585MC.

## Coste por fotograma

| Cámara | SNR | Media (ms) | Mediana (ms) | Máximo (ms) |
| --- | --- | --- | --- | --- |
| 585MC | 25 | 112,0 | 59,4 | 1278,3 |
| 585MC | 45 | 111,8 | 62,2 | 1109,5 |
| 585MC | 80 | 110,3 | 63,2 | 1080,4 |
| RASA | 25 | 316,4 | 69,6 | 3890,3 |
| RASA | 45 | 317,5 | 63,9 | 4152,5 |
| RASA | 80 | 314,3 | 68,4 | 3818,4 |

Ambos métodos son equivalentes en coste (mediana de 59 a 70 ms por fotograma en el detector propio y 67,7 ms en greenExcess en SNR 45, dominado por cargar el PNG). Los máximos de 1,0 a 4,2 s son atípicos de primera carga o de caché de disco y no representan el coste normal.

## Decisión

- Mantener el detector propio para la 585MC: 100 % de detección y 0 falsos positivos y negativos en los tres niveles de SNR.
- Mantener el detector propio para la RASA: 100 % de detección y entre el 82,1 % y el 96,6 % de acierto en la punta (≤ 30 px) según el nivel de SNR, con mediana de ~5,2 px.
- No adoptar greenExcess como puerta de decisión en esta configuración.

## Limitaciones

- **greenExcess es una reimplementación** a partir de la cabecera `green_excess.h`, no la función compilada de dpot. Además, no tapa la estrella principal y usa los parámetros del detector propio, sin ajustar. El resultado puede cambiar con la función real o con parámetros propios.
- **Datos sintéticos.** El modelo de cielo, de haz y de ruido es el del generador. No sustituye a capturas reales con nubes, aberraciones ópticas o variaciones de ganancia.
- **Resolución de prueba** de 800 × 600 píxeles, no la nativa. El coste en resolución nativa no se ha medido.
- La **validación con datos reales** queda pendiente.

## Comparación con lo esperado

1. **585MC: el detector propio encuentra el haz en todos los fotogramas con haz, en los tres niveles de SNR** (50 a 51 fotogramas por nivel). No hay falsos positivos ni falsos negativos en ningún nivel. Aunque el pico efectivo baja hasta 15,6 ADU en el SNR 25, el haz se detecta igual.
2. **585MC: la precisión no empeora al bajar el SNR.** La mediana del error de punta está entre 19 y 25 px en los tres niveles, y el error angular medio entre 1,2° y 1,9°. No hay tendencia monótona con el SNR; con los conjuntos actuales, la variación entre niveles es atribuible a la composición de las series.
3. **585MC: el máximo de error de punta (105 a 107 px) aparece en fotogramas de series intermitentes y de línea**, donde el segmento es largo y el brillo uniforme no permite distinguir la punta. Es el punto débil de la 585MC, no un fallo de detección.
4. **RASA: la detección es completa (100 %) y el criterio de punta (≤ 30 px) se cumple en la mayoría de fotogramas con haz**, mejorando con el SNR: 23/28 (82,1 %) en SNR 25, 25/28 (89,3 %) en SNR 45 y 28/29 (96,6 %) en SNR 80. La mediana del error de punta se mantiene en torno a 5,2–5,3 px en los tres niveles, aunque hay valores atípicos altos (máximos de 118,7 a 166,3 px).
5. **RASA: el error angular es sistemáticamente mayor que en la 585MC** (mediana de 4° a 5° frente a 1° a 2°). El cono tiene un extremo claramente más brillante, pero el segmento de la 585MC y la asignación de extremos sin orden hacen que su ángulo sea más estable.
6. **Falsos positivos:** cero en todas las series sin haz de ambas cámaras y en los tres niveles. El detector no inventa haces en las condiciones de este experimento.
7. **greenExcess frente al detector propio (585MC, SNR 45):** ambos se han medido sobre el mismo conjunto (51 fotogramas con haz y 12 sin haz). greenExcess pierde 3 de 51 haces (5,9 % de falsos negativos; 94,1 % de detección frente al 100 % del detector propio). Su mediana de error de punta (20,26 px frente a 23,94 px) y su máximo (65,20 px frente a 106,82 px) son mejores, pero su media de punta (25,09 px frente a 23,93 px) y su error angular (media 4,13° y máximo 18,31° frente a 1,49° y 4,39°) son peores. En esta configuración **no se complementan**: greenExcess descarta haces que el método propio sí encuentra y presenta errores angulares más altos. El método propio domina en detección y en estabilidad angular.

## Cómo repetirlo

Generación de bancos y ejecución del test (desde `prototypes/python/deteccion_haz`):

- Generar los bancos con el script de batería, uno por nivel de SNR.
- Cambiar `CARPETAS_PRUEBAS` en `test.py` a `pruebas/snr25`, `pruebas/snr45` o `pruebas/snr80`.
- Para greenExcess, importar `deteccion_haz_greenExcess_dpot` en lugar de `deteccion_haz` en `test.py`, solo sobre `pruebas/snr45`.
- Guardar la salida de cada ejecución como fichero de registro.[cite: 9, 10]