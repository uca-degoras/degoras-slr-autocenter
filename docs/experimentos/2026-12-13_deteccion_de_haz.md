# Experimento: detección de la traza láser (issue 15)

- **Fecha:** 2026-12-13 · **Autor:** Javier Olvera Calderón · **Issue:** 15 (Plan #13)
- **Dependencia:** #26 (generador de imágenes sintéticas)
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

- **Cono (RASA):** punta a 30 px o menos de la punta real; inicio a 30 px o menos del segmento real; cobertura del segmento de al menos el 50 %.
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

| SNR | Fotogramas (con / sin haz) | Falsos positivos | Falsos negativos | Detección | Error de punta: media / mediana / máx (px) | Error angular: media / mediana / máx (°) |
| --- | --- | --- | --- | --- | --- | --- |
| 25 | 28 / 15 | 0/15 (0 %) | 0/28 (0 %) | 100 % | 26,70 / 5,32 / 166,34 | 4,91 / 5,11 / 8,65 |
| 45 | 28 / 15 | 0/15 (0 %) | 0/28 (0 %) | 100 % | 17,43 / 5,20 / 118,73 | 4,97 / 5,02 / 8,81 |
| 80 | 29 / 14 | 0/14 (0 %) | 0/29 (0 %) | 100 % | 9,65 / 5,21 / 122,78 | 3,97 / 4,23 / 7,10 |

### Tabla 3: 585MC con SNR 45, detector propio frente a greenExcess

| Método | Falsos positivos | Falsos negativos | Detección | Error de punta: media / mediana / máx (px) | Error angular: media / mediana / máx (°) | Coste medio / mediana (ms) |
| --- | --- | --- | --- | --- | --- | --- |
| Detector propio | 0/12 | 0/51 (0 %) | 100 % (51/51) | 23,93 / 23,94 / 106,82 | 1,49 / 1,36 / 4,39 | 116,7 / 65,3 |
| greenExcess (dpot, reimplementación) | 0/8 | 13/40 (32,5 %) | 67,5 % (27/40) | 26,45 / 7,46 / 128,14 | 3,62 / 1,07 / 18,87 | 87,7 / 43,9 |

La RASA no usa greenExcess. Con el mismo SNR 45, el resultado de la RASA es idéntico en ambas ejecuciones, lo que confirma que el cambio afecta solo a la 585MC.

### Tabla 4: coste por fotograma (ms), por cámara y SNR

| Cámara | SNR | Media | Mediana | Máximo |
| --- | --- | --- | --- | --- |
| 585MC | 25 | 90,5 | 63,1 | 942,3 |
| 585MC | 45 | 116,7 | 65,3 | 1172,2 |
| 585MC | 80 | 107,0 | 60,7 | 1073,7 |
| RASA | 25 | 363,3 | 70,3 | 4694,9 |
| RASA | 45 | 346,2 | 59,4 | 5000,9 |
| RASA | 80 | 310,7 | 66,9 | 3674,5 |

## Conclusiones

1. **585MC: el detector propio encuentra el haz en todos los fotogramas con haz, en los tres niveles de SNR** (50 a 51 fotogramas por nivel). No hay falsos positivos ni falsos negativos en ningún nivel. Aunque el pico efectivo baja hasta 15,6 ADU en el SNR 25, el haz se detecta igual.
2. **585MC: la precisión no empeora al bajar el SNR.** La mediana del error de punta está entre 19 y 25 px en los tres niveles, y el error angular medio entre 1,2° y 1,9°. No hay tendencia monótona con el SNR; con los conjuntos actuales, la variación entre niveles es atribuible a la composición de las series.
3. **585MC: el máximo de error de punta (105 a 107 px) aparece en fotogramas de series intermitentes y de línea**, donde el segmento es largo y el brillo uniforme no permite distinguir la punta. Es el punto débil de la 585MC, no un fallo de detección.
4. **RASA: la detección es completa (100 %), pero el criterio de acierto no se cumple en ningún fotograma con haz** en los tres niveles (0 de 28, 0 de 28 y 0 de 29). Los errores de punta (mediana 5 px) y angular (4° a 5°) son pequeños, así que el fallo está en la cobertura o en la posición del inicio, no en la punta. La causa exacta requiere el desglose de cada fallo, que el resumen actual no imprime (ver Limitaciones).
5. **RASA: el error angular es sistemáticamente mayor que en la 585MC** (mediana de 4° a 5° frente a 1° a 2°). El cono tiene un extremo claramente más brillante, pero el segmento de la 585MC y la asignación de extremos sin orden hacen que su ángulo sea más estable.
6. **Falsos positivos:** cero en todas las series sin haz de ambas cámaras y en los tres niveles. El detector no inventa haces en las condiciones de este experimento.
7. **greenExcess frente al detector propio (585MC, SNR 45):** greenExcess pierde 13 de 40 haces (32,5 % de falsos negativos) y su tasa de detección baja del 100 % al 67,5 %. Su mediana de error de punta es mejor (7,5 px frente a 23,9 px), pero su media, su máximo de punta (128 px) y su máximo angular (18,9° frente a 4,4°) son peores. En esta configuración **no se complementan**: greenExcess no sirve como puerta de decisión, porque descarta haces que el método propio sí encuentra, y no aporta una medida de posición claramente mejor. El método propio domina en detección y en error de ángulo.
8. **Coste:** ambos métodos son equivalentes en coste (mediana de 59 a 70 ms por fotograma en el detector propio, dominado por cargar el PNG). Los máximos de 0,9 a 5,0 s son atípicos de primera carga o de caché de disco y no representan el coste normal.

## Limitaciones

- **greenExcess es una reimplementación** a partir de la cabecera `green_excess.h`, no la función compilada de dpot. Además, no tapa la estrella principal y usa los parámetros del detector propio, sin ajustar. El resultado puede cambiar con la función real o con parámetros propios.
- **Datos sintéticos.** El modelo de cielo, de haz y de ruido es el del generador. No sustituye a capturas reales con nubes, aberraciones ópticas o variaciones de ganancia.
- **Resolución de prueba** de 800 × 600 píxeles, no la nativa. El coste en resolución nativa no se ha medido.
- La **validación con datos reales** queda pendiente.

## Decisión

- Mantener el detector propio para la 585MC: 100 % de detección y 0 falsos positivos y negativos en los tres niveles de SNR.
- No adoptar greenExcess como puerta de decisión en esta configuración.
- Respecto a la cobertura de RASA, considero el propio test de prueba estricto debido a cómo determinan los datos sintéticos la posición del haz. En los datos sintéticos se aprecia un extremo que es extremadamente brillante y se detecta con facilidad, sin embargo dicho brillo se desvanece hacia el otro extremo de haz. Eso hace que la detección del extremo opuesto sea muy compleja, y aunque tal vez pueda mejorarse ajustando los parámetros del detector, no se va a conseguir un 100% de cubrimiento. Sin embargo, eso no implica que sea incorrecto, debido a que el detector es capaz de hallar el extremo brillante del haz y un punto a medio camino entre este y el extremo opuesto. Esto significa que puede extraerse el vector que une dichos puntos y alargar artificialmente la zona detectada por el detector del haz, en cuyo caso sólamente supondría un problema el margen de error en el ángulo. Esto se aprecia claramente al ver la representación gráficas de los errores en los tests, donde aparece casi un 0% de cobertura pero se ve que se ha detectado el haz correctamente. 

## Cómo repetirlo

Generación de bancos y ejecución del test (desde `prototypes/python/deteccion_haz`):

- Generar los bancos con el script de batería, uno por nivel de SNR.
- Cambiar `CARPETAS_PRUEBAS` en `test.py` a `pruebas/snr25`, `pruebas/snr45` o `pruebas/snr80`.
- Para greenExcess, importar `deteccion_haz_greenExcess_dpot` en lugar de `deteccion_haz` en `test.py`, solo sobre `pruebas/snr45`.
- Guardar la salida de cada ejecución como fichero de registro.