# Detección y centroide del satélite: métodos probados y cómo repetir las pruebas

- **Fecha:** 2026-12-26 · **Autor:** Francisco Ramón Sáez Isnard · **Issue:** #27 (Plan #14)
- **Pregunta:** ¿con qué método se detecta el satélite y se mide su centroide en las imágenes de la RASA y de la 585MC,
  también con el haz láser en la imagen, y con qué error, falsos positivos, falsos negativos y coste?
- **Resultado esperado:** no se fijó ninguno por adelantado.
- **Estado:** en desarrollo
- **Pruebas anteriores del detector base:** [2026-12-23_pruebas_satelite_estatico.md](2026-12-23_pruebas_satelite_estatico.md)

Este resumen sigue la [plantilla](PLANTILLA.md). El detalle está en las secciones numeradas, con una prueba por apartado
(E1 a E14).

## Técnica

- **585MC (`colores`, `satelite_585.py`):** separa el satélite del láser por el color; el color del láser se estima en
  cada fotograma a partir del haz (E14).
- **RASA (`orientado`, `satelite_orientado.py`):** detector de objetos compactos sobre la mediana temporal
  (`satelite_estatico.py`), con un paso previo que quita el haz con un top-hat lineal orientado y preferencia por su
  punta (E9).
- **Centroide (las dos):** en ventana (`ventana`), sobre el fotograma actual (E10).

## Parámetros

| Parámetro | RASA | 585MC |
|---|---|---|
| Fotogramas de la mediana temporal | 5 | 3 |
| Umbral de detección (SNR de pico) | 5; dentro del haz, 7 | 5 (haz: 6) |
| Fotogramas para confirmar | 3 | 3 |
| Puerta de seguimiento | 8 px | 6 px de trabajo |
| Haz: segmento del top-hat, orientaciones | 9 px, 5 | — |
| Haz: razón de ejes mínima, distancia preferente a la punta | 1,4; 15 px | — |
| Color del láser (R/G, B/G) | — | estimado; si no se puede, 0,10 y 0,20 |
| Tolerancia de acierto en sintéticas | 3 px | 10 px (15 px en E7 y E11) |

## Datos usados

- **Sintéticas:** `pruebas/generar_sinteticas_new.py`, con semillas y opciones en cada prueba (apartado 4).
- **Reales:** series del ROA del 28/10 y el 5/11 (nombres de las carpetas), RASA-8 + ASI2600MM y SFEL + ASI585MC. No
  están en el repositorio (apartado 3).

## Métrica

Verdaderos y falsos positivos y negativos por fotograma, y error de centroide en píxeles reales (mediana y percentil
95), contra la verdad del generador (apartado 4). En fotos reales no hay verdad: se cuentan fotogramas confirmados,
dispersión y temblor de la posición.

## Resultado

| Caso (sintéticas, salvo la última fila) | RASA `orientado` | 585MC `colores` |
|---|---|---|
| Detección / falsas alarmas | 72,7 % / 0 % (E9) | 90,9 % / 0 % con color de haz fijo; 89,6 % / 0 % variable (E14) |
| Error mediano de centroide, satélite quieto sin haz | 0,12 px = 0,23″ (E11) | 0,41 px = 0,03″ (E11) |
| Saturación marcada | 268 de 276; los 8 restantes no saturaban (E11) | 288 de 288 (E11) |
| Fotos de satélite, fotogramas confirmados | 4.968 de 7.378 (E5) | sin total; ver E14 |

Las cifras de detección de las dos cámaras son de baterías distintas y no se pueden comparar entre sí.

## Comparación con lo esperado

No se fijó un resultado esperado. Lo que no salió como se suponía: el color fijo del láser en la 585MC (E14), las
sintéticas sin estrellas visibles (apartado 8) y el temblor del centroide en fotos reales (E13).

## Coste por fotograma

En Python, un proceso, sin lectura de disco, en un equipo de 16 hilos (E11): RASA `orientado`, 470 ms sin haz y 562 ms
con haz; 585MC `colores`, 952 y 966 ms. Los 100 ms son el objetivo de la versión en C++, con la que no se ha medido
(toolchain ucrt64/clang64: no se aplica).

## Decisión

`colores` en la 585MC y `orientado` en la RASA, **en desarrollo**. La tabla completa, con lo descartado y el motivo,
está en el [apartado 1](#1-decisión).

## Limitaciones

Sin posiciones reales no se mide el acierto en fotos reales. La RASA pierde el objeto en la punta saturada del haz. El
resto, en los apartados [7](#7-límites-y-trabajo-pendiente) y [8](#8-problemas-conocidos-revisión-del-2712).

## Cómo repetirlo

Preparación en el [apartado 3](#3-preparación), un comando por prueba en el [apartado 5](#5-pruebas) y uso de los
detectores en el [apartado 6](#6-cómo-usar-los-métodos-elegidos).

## 1. Decisión

| Cámara | Método | Decisión | Motivo | Prueba |
|---|---|---|---|---|
| 585MC | `colores`, con el color del láser estimado en cada fotograma | **Elegido** | En sintéticas, 90,9 % de detección y 1 falsa alarma en 4.860 fotogramas con el haz de color fijo; 89,6 % y ninguna con el color variable. En fotos reales no se ha podido comprobar la mejora | E14 |
| 585MC | `luminancia` | Referencia | Menos detección (57 a 58 %) y más falsas alarmas (5,4 a 6,4 %): no ve el satélite dentro del haz. En la pasada antigua de fotos reales daba casi lo mismo que `colores` | E4, E14 |
| RASA | `orientado`, SNR 7 en el haz | **Elegido, en desarrollo** | Con estrellas visibles, mide con el haz cerca o dentro en muchos fotogramas en los que `actual` no detecta (E11), y en las series reales de satélite confirma 4.968 fotogramas frente a 2.243 (E5, sin medir el acierto). El umbral se eligió con sintéticas antiguas (E3). Falla con el objeto en la punta saturada del haz | E3, E5, E8, E9, E11 |
| RASA | `actual` (`satelite_estatico.py`) | Base y referencia | `orientado` es este mismo detector con un paso previo | E1 a E5 |
| RASA | `resta` | Descartado | No mejora de forma clara a `actual`: 9 puntos más de detección y 1,7 % de falsas alarmas en E1; la misma detección y el triple de falsas alarmas en E2 | E1, E2 |
| RASA | `dog`, `adaptado` | Descartados por ahora | 18 % y 25 % de falsas alarmas. No se les probó el umbral dentro del haz | E2 |
| RASA | `hessiano` | Descartado | 0 % de detección con el satélite descentrado | E2 |
| RASA | `combinado` | Descartado sin medir del todo | Usa `hessiano`, que falla descentrado (E2), pero solo dentro del haz y con otro umbral; `combinado` nunca se midió descentrado | E1 |
| RASA | `antiguo` (movimiento relativo al campo) y prototipos anteriores | Descartados y borrados | Falsos positivos. Están en el historial de git, commit `c885f4f` | — |

**Centroide** (las dos cámaras):

| Qué | Opción | Decisión | Motivo | Prueba |
|---|---|---|---|---|
| Técnica | `ventana` | **Elegida** | Menos error que `cog`; es la de `measureSpot` de `dpot` | E7, E11 |
| Técnica | `gauss` | No elegida | Error parecido al de `ventana` | E7, E11 |
| Técnica | `cog` | Descartada | La de más error | E7, E11 |
| Imagen | fotograma actual | **Elegida** (revisión del 29/12) | Sin el retraso de la mediana cuando el satélite se mueve o la montura corrige. En la RASA real tiembla más (0,27 frente a 0,05 px), pero es insignificante para el apuntado | E10, E13 |
| Imagen | mediana temporal | Descartada para medir (sigue para detectar) | Va por detrás del satélite: 0,9 a 6,7 px según velocidad | E10 |
| Imagen | resta de fotogramas | Descartada | Borra al satélite quieto y en la 585MC yerra 9 a 23 px | E10 |

**«Elegido» no significa resuelto.** En fotos reales no hay posición verdadera, así que la elección de la RASA se apoya
en sintéticas.

**Atención:** las cifras sintéticas de la RASA de E1 (primera tabla), E2, E3 y E7 se obtuvieron casi sin estrellas
visibles (E9, E10, E11 y la repetición de E1 ya las llevan): ver el [apartado 8](#8-problemas-conocidos-revisión-del-2712). Las sintéticas de
la 585MC no tienen ninguna estrella.

## 2. Ficheros

En `prototypes/python/prototipo_satelite/`:

| Fichero | Qué es |
|---|---|
| `satelite_orientado.py` | Método elegido para la RASA |
| `satelite_585.py` | Método elegido para la 585MC (`colores`) |
| `satelite_estatico.py` | Detector base y lector de PNG, FIT y AVI |
| `pruebas/temblor_centroide.py` | Temblor del centroide en series reales (E13) |
| `marcar_detecciones.py` | Guarda los fotogramas con las detecciones de `satelite_estatico.py` |
| `test_satelite_estatico.py`, `evaluar_sinteticas.py` | Tests del detector base |
| `test_satelite_orientado.py`, `test_satelite_585.py` | Tests de los métodos elegidos |
| `pruebas/` | Scripts que reproducen este documento. Incluye métodos **que no se usan** |

En `pruebas/`, `deteccion_convoluciones.py` (`resta`, `dog`, `hessiano`, `adaptado`) y `rasa_combinado.py`
(`combinado`) contienen los métodos descartados. Se conservan para repetir E1 y E2, y también hacen falta para E3 y E5:
`menu_satelites.py`, del que dependen esos scripts, los importa.

## 3. Preparación

Todos los comandos se ejecutan desde la raíz del repositorio. En las tablas y comandos, `$P` es
`prototypes/python/prototipo_satelite/pruebas`.

```
pip install -r prototypes/python/prototipo_satelite/pruebas/requirements.txt
```

Probado con Python 3.12.10 en Windows, en un equipo de 16 hilos. Conviene definir `OMP_NUM_THREADS=1` antes de las
pruebas en paralelo y `PYTHONUTF8=1` para la salida por consola.

**Datos reales (no están en el repositorio).** Fotos y vídeos del ROA: carpeta `PINF`, con `Celestron/` (RASA,
6248×4176) y `Rx/` (585MC, 3840×2160), cada una como `<objetivo>/<sesión>/`, más los vídeos grandes `.AVI` sueltos.
En los comandos, `<PINF>` es esa carpeta y `<SUELTOS>` la de los vídeos sueltos. Son unos 245 GB, 86 series y 17.443
fotogramas.

**Generador.** `$P/generar_sinteticas_new.py` es una copia de `prototypes/python/generar_sinteticas.py` con la opción
`--field-vel` añadida (las estrellas se mueven, como cuando la montura sigue al satélite). Desde el 27/12 admite además
estrellas con brillo en ley de potencias (`--star-peak-min`, `--star-alpha`) y un haz cuya punta sigue al satélite
(`--beam-tip-offset`).

**Resultados guardados.** Los scripts que continúan al relanzarse guardan una huella del código y de las opciones
(`pruebas/huella.py`); si han cambiado, se paran y piden una salida nueva.

**Píxeles calientes.** `$P/calientes_rasa.json` (366 píxeles) se usa en las pasadas sobre fotos reales. Las sintéticas
no usan mapa.

## 4. Cómo son las sintéticas

Ejemplo de una serie de la RASA (haz cerca, SNR 10, semilla 102):

```
python prototypes/python/prototipo_satelite/pruebas/generar_sinteticas_new.py --camera RASA --satellite-pos 3060 2110 --satellite-snr 10 --num-frames 30 --seed 102 --satellite-vel 0.4 -0.2 --num-stars 1991 --field-vel -52 36 --star-trail-px 22 --star-peak-min 1.0 --saturate --laser-beam --beam-style cone --beam-tip 3070 2155 --beam-angle 90 --laser-snr 75 --out-dir salida
```

| Variante | Cambio |
|---|---|
| Sin satélite (mide falsas alarmas) | `--satellite-snr 0` |
| Sin haz | quitar desde `--laser-beam` hasta `--laser-snr 75` |
| Haz cerca / dentro / lejos | punta del haz en el satélite + (10, 45) / (0, −150) / (640, 45) |
| Haz en la punta | `--beam-tip-offset 0 0` en lugar de `--beam-tip`: la punta sigue al satélite |

**Estrellas de la RASA.** El brillo se ajustó a las series reales en seguimiento. En las siete series PNG de satélite,
`posiciones_brillantes` encuentra entre 10 y 120 manchas por fotograma y el pico mediano sobre el fondo (estrellas a 5σ)
va de 21 a 67 ADU (159 en ETALON2). Se repite con `python $P/pruebas/medir_estrellas.py <PINF>/Celestron`.
En la sintética sin haz o con el haz
en la punta salen unas 30 a 40 manchas y unos 32 ADU. Las brillantes de la sintética tienen más flujo que las reales y
todos los trazos son iguales y rectos. `--saturate` satura de verdad una estrella.

**Las tablas de E1 a E3 y E7 se obtuvieron con las sintéticas anteriores** (sin estrellas visibles y sin la posición
`punta`). Para repetirlas tal cual hay que usar el código del commit `3dbb44c`; con el actual salen otras series.
**E9, E10 y E11 se han repetido con estrellas visibles.** Las sintéticas de la 585MC
no tienen estrellas (`--num-stars 0`), ni antes ni ahora.

La verdad de cada fotograma queda en `salida/ground_truth.json`. En la 585MC se usa `--camera 585MC`,
`--satellite-pos 1968 1140`, `--satellite-vel 2 -1`, `--num-stars 0` y `--laser-snr 60`; los desplazamientos del haz
son (450, −200) cerca, (0, −200) dentro y (900, −200) lejos.

**Color del haz en la 585MC.** Las sintéticas de E1, E7, E10 y E11 dan al haz verde siempre el mismo color: el láser se
cuela en rojo y en azul con un 0,05 de lo que da en verde. Con eso no se veía un fallo del detector (E14). Desde el
29/12 el generador admite `--laser-leak-range MIN MAX`: sortea en cada serie la fracción de rojo y, por separado, la de
azul (semilla `[semilla, 532]`), la varía ±0,02 de un fotograma a otro y la guarda en `ground_truth.json`
(`laser_leak_rb`). Sin la opción las imágenes son idénticas píxel a píxel a las de antes. Se usa con

```
python prototypes/python/prototipo_satelite/pruebas/bateria_sinteticas.py <carpeta_salida> --camaras 585MC --haz-variable --procesos 5
```

**El rango, 0,05 a 0,35, es un supuesto.** En las fotos reales el color del haz no se ha podido medir con fiabilidad: el
haz es débil (10 a 23 niveles en verde) y el degradado del fondo llega a dar valores negativos, imposibles. El estimador
de `pruebas/color_haz.py` solo acierta en sintéticas sin satélite.

**Puntuación.** Se cuentan los fotogramas 12 a 29 de cada serie:

| Grupo | Hay satélite | El algoritmo confirma |
|---|---|---|
| Verdadero positivo | sí | a 3 px o menos (RASA) o 10 px o menos (585MC) |
| Falso negativo | sí | nada |
| Falso positivo | sí o no | algo donde no hay satélite |
| Verdadero negativo | no | nada |

Detección = verdaderos positivos entre fotogramas con satélite. Falsas alarmas = falsos positivos entre todos los
fotogramas.

## 5. Pruebas

### E1. Batería grande (468 series)

```
python prototypes/python/prototipo_satelite/pruebas/bateria_sinteticas.py <carpeta_salida> --procesos 9
```

Semillas 102, 1 y 2. Genera `tabla_sinteticas.xlsx` y continúa si se relanza. Con el código actual son 585 series, porque
se ha añadido el haz en la punta.

| Cámara y método | Detección | Falsas alarmas |
|---|---|---|
| RASA `actual` | 27,8 % | 0 % |
| RASA `resta` | 37,2 % | 1,7 % |
| RASA `dog` | 46,0 % | 13,0 % |
| RASA `hessiano` | 70,2 % | 10,0 % |
| RASA `combinado` | 60,5 % | 13,6 % |
| 585MC `colores` | 90,0 % | 0 % |
| 585MC `luminancia` | 74,8 % | 5,4 % |

**Las cifras de la RASA tienen un sesgo:** el satélite estaba en el centro de búsqueda y el programa elige el
candidato más cercano al centro. Con el satélite descentrado (E2), `hessiano` pasa a 0 % de detección, así que su cifra
de aquí no es válida. `combinado`, que lo usa dentro del haz, no se ha repetido. E1 y E2 no se pueden comparar entre
sí: además de la posición del satélite cambian el arreglo del haz lejos, los SNR y los tipos de imagen. Las sintéticas de la 585MC
favorecen a la separación por colores (sin estrellas y con colores ideales).

**Repetida el 28/12** con las sintéticas con estrellas visibles, el haz en la punta (585 series) y el centroide en el
fotograma actual. Cambian varias cosas a la vez: la diferencia con la tabla anterior no se puede atribuir a una sola.

| Cámara y método | Detección | Falsas alarmas |
|---|---|---|
| RASA `actual` | 34,0 % | 0,1 % |
| RASA `resta` | 41,6 % | 6,3 % |
| RASA `dog` | 48,1 % | 19,5 % |
| RASA `hessiano` | 66,8 % | 8,2 % |
| RASA `combinado` | 49,5 % | 25,1 % |
| 585MC `colores` | 78,6 % | 2,4 % |
| 585MC `luminancia` | 57,7 % | 6,4 % |

| Posición del haz | RASA `actual`, detección / falsas | 585MC `colores`, detección / falsas |
|---|---|---|
| sin haz | 80,8 % / 0 % | 96,3 % / 0 % |
| lejos | 59,2 % / 0 % | 97,2 % / 0 % |
| cerca | 29,8 % / 0 % | 95,7 % / 0 % |
| dentro | 0 % / 0 % | 60,2 % / 0,1 % |
| en la punta | 0 % / 0,6 % | 51,3 % / 11,9 % |

Las falsas alarmas de `colores` salen casi todas del satélite en la punta del haz. **E1 no incluye el método elegido
para la RASA** (`DetectorOrientado`): se mide en E9. Las sintéticas de la 585MC siguen sin estrellas. **Las filas de
`colores` son del código anterior a E14.**

### E2. Kernels con el satélite descentrado (60 series)

```
python prototypes/python/prototipo_satelite/pruebas/comparar_kernels.py <informe.md>
```

Semillas 102, 1 y 2. Satélite sorteado hasta 150 px del centro. Incluye el arreglo del haz lejos
(`posiciones_sin_haz`, incluido en `satelite_orientado.py`): las manchas del haz no cuentan para detectar movimientos de la montura.

| Método | Detección | Falsas alarmas |
|---|---|---|
| `actual` | 54,1 % | 1,8 % |
| `resta` | 54,1 % | 5,6 % |
| `dog` | 59,4 % | 17,7 % |
| `hessiano` | 0 % | 59,3 % |
| `adaptado` (gaussiana menos media local) | 64,5 % | 25,0 % |
| `orientado` sin umbral extra | 70,4 % | 13,3 % |

Solo hay 3 series por combinación: diferencias pequeñas entre métodos no son significativas.

**E2 y E3 usan la variante de convolución** (`deteccion_convoluciones.py`), no `DetectorOrientado`: no prefiere la punta y,
con el código actual, mide el centroide en el fotograma actual **sin quitar el haz**. Sus cifras no son las del método
elegido y solo se repiten tal cual con el commit `3dbb44c`.

### E3. Umbral dentro del haz para `orientado` (80 series)

```
python prototypes/python/prototipo_satelite/pruebas/barrido_umbral_orientado.py <informe.md>
```

Semillas 3 a 6, satélite descentrado, con el arreglo del haz lejos. Las estrellas de estas sintéticas casi no son
visibles (apartado 8): las falsas alarmas no incluyen las que causarían las estrellas.

| Método | Detección | Falsas alarmas |
|---|---|---|
| `actual` | 52,0 % | 1,5 % |
| `orientado`, SNR 5 en el haz | 65,4 % | 15,6 % |
| **`orientado`, SNR 7 en el haz** | **70,7 %** | **0,1 %** |
| `orientado`, SNR 9 en el haz | 66,4 % | 0 % |
| `orientado`, SNR 12 en el haz | 64,8 % | 0 % |

| Posición del haz | `actual` | `orientado` 7 |
|---|---|---|
| Sin haz o lejos | igual que `orientado` | igual que `actual` |
| Cerca, SNR 8 | 3 % | 92 % |
| Dentro, SNR 15 | 25 % | 92 % |
| Dentro, SNR 10 o menos | no detecta | no detecta |

El valor 7 se eligió sobre estas mismas series, así que su 70,7 % / 0,1 % es optimista. Ningún otro método recibió un
umbral dentro del haz.

### E4. Fotos reales, todos los métodos

```
python prototypes/python/prototipo_satelite/pruebas/detecciones_reales.py <PINF> <SUELTOS> <salida> --calientes prototypes/python/prototipo_satelite/pruebas/calientes_rasa_71.json
```

86 series. Se hizo con el mapa antiguo de 71 píxeles. No hay posición verdadera. En la RASA se pasaron `actual`, `resta`,
`dog`, `hessiano` y `combinado`: **faltan `orientado` y `adaptado`**.

Revisión visual de Francisco Ramón Sáez:

- **STARLETTE:** el satélite es tan tenue que casi nunca se localiza a ojo.
- **TANDEMX:** lo marca, pero hay un segundo objeto blanco brillante.
- **PAZ:** el único caso sin detección es cuando el satélite sale como una línea, supuestamente porque se movió la
  cámara.
- **585MC:** `colores` y `luminancia` dan casi lo mismo en todas las series. La ventaja de `colores` solo se ha visto
  en sintéticas.
- **RASA:** ningún método de esta pasada resultaba fiable.

### E5. Fotos reales de la RASA con el mapa nuevo: `actual` y `orientado`

```
python prototypes/python/prototipo_satelite/pruebas/detecciones_reales_orientado.py <PINF> <SUELTOS> <salida> --algoritmos actual orientado
```

En esta pasada «orientado» es la variante de convolución. Para medir `DetectorOrientado` se usa
`--algoritmos actual detector`.

44 series, 8.700 fotogramas, sin el arreglo del haz lejos. `satelite_orientado.py` lo incluye desde el 27/12, así que
estas cifras no son las del script actual en las series con el haz lejos de la zona central.

| | `actual` | `orientado` 7 |
|---|---|---|
| Fotogramas confirmados | 3.352 | 5.133 |

Estos totales **incluyen las series de estrellas** y se sumaron sin script. El informe que genera ahora el comando
(`reporte_reales.md`) trae los totales separados en satélites y estrellas.

**Confirmar más no es acertar más,** y sin posición verdadera estas cifras no dicen nada del acierto en sintéticas ni
en fotos. Fallos y dudas de `orientado` encontrados:

- **STAR_ALTAIR `19_18_39Z`: se equivoca y `actual` acierta.** El resplandor de la estrella se toma por haz, la resta
  la deforma, se descarta por alargada y el detector se engancha a otro punto en (3110, 2054).
- **TERRASARX: dos objetos.** Uno en la punta del haz (3084, 2066), que casi desaparece con la resta, y otro a su
  izquierda (3038, 2069), que es el marcado. No sabemos cuál es el objetivo.

**Repetida el 29/12 con `DetectorOrientado`** (`--algoritmos actual detector`), el método elegido y el código actual.
44 series; los totales salen del informe.

| Series | Fotogramas | Confirmados por `actual` | Confirmados por `detector` |
|---|---|---|---|
| 25 de satélite | 7.378 | 2.243 | 4.968 |
| 19 de estrella | 1.322 | 1.018 | 1.034 |

Sigue sin medir el acierto. A revisar, comparando posiciones y dispersión del informe:

- **STAR_DENEB `19_12` (vídeo): los 43 px frente a 1,9 px no son una regresión** (revisado el 30/12, detalle abajo).
- **STAR_SALM `22_25_16Z` y `22_26_04Z`:** `detector` marca unos 5 px a la izquierda de `actual`, sobre una estrella.
- **TERRASARX:** cada uno sigue un objeto distinto (x ≈ 3083 frente a 3041), ver E8.
- STAR_ALTAIR `19_18_39Z`, el fallo anotado arriba, ya no aparece: los dos marcan (3057, 2113).

**STAR_DENEB `19_12`.** DENEB solo está en los fotogramas 0 a 82. Después la montura cambia de campo (trazos en el 110)
y cada variante se engancha a una estrella débil distinta, separadas unos 300 px; ninguna es DENEB.

```
python prototypes/python/prototipo_satelite/pruebas/dispersion_tramos.py <salida de E5>/registro/<CSV de DENEB> 82
```

| Fotogramas | `actual`: confirmados, dispersión | `detector`: confirmados, dispersión |
|---|---|---|
| 0 a 82 (DENEB) | 78; 0,51 px | 78; 0,51 px |
| 83 a 253 (otro campo) | 77; 30,28 px | 81; 31,83 px |

La cifra de la serie entera es un efecto de la métrica: es una mediana de distancias, `actual` tiene algo más de la
mitad de sus confirmados en DENEB (78 de 155) y `detector` algo menos (78 de 159).

Sí hay un fallo de `detector`: **en el fotograma 32 marca a 12 px de DENEB**; en el resto del tramo los dos coinciden.
No hay láser, pero `mascara_haz` toma por haz una zona del cielo, que en ese fotograma incluye a DENEB, y el top-hat la
borra (de 255 a 11 ADU). Sin corregir.

### E6. Mapa de píxeles calientes

```
cp prototypes/python/prototipo_satelite/pruebas/calientes_rasa_71.json <mapa>
python prototypes/python/prototipo_satelite/pruebas/mapa_calientes_todo.py <PINF> <SUELTOS> --salida <mapa>
```

El mapa anterior (71 píxeles) solo leía PNG. Había un píxel en (3065, 2008) que solo destaca en los vídeos y que
`actual` confirmaba como satélite en 396 fotogramas (**cifra sin script: no se puede repetir con un comando**). Al construir el mapa también con FIT y AVI se añadieron 295
píxeles sueltos y esas confirmaciones pasaron a 0. El script **suma** al mapa que se le pasa en `--salida` (por
defecto, el de 366); por eso se parte de una copia del de 71. No se ha comprobado con una toma oscura.

### E7. Error de centroide, saturación y coste

```
python prototypes/python/prototipo_satelite/pruebas/centroide_y_coste.py <informe.md> --procesos 10
```

120 series de 20 fotogramas, semillas 1 a 3, satélite **quieto** en una posición subpíxel sorteada, con las cuatro
posiciones del haz. Se miden los fotogramas 8 a 19 confirmados a menos de 3 px (RASA) o 15 px (585MC). El SNR más alto
de cada cámara (80 y 60) satura el satélite. Las técnicas son centro de gravedad (`cog`), centroide en ventana
(`ventana`, como `measureSpot` de `dpot`) y ajuste gaussiano (`gauss`). Están reimplementadas en Python: **no se ha
ejecutado `dpot`**.

Error mediano en píxeles reales, satélite sin saturar (entre paréntesis, percentil 95):

| Cámara y método | Haz | `cog` | `ventana` | `gauss` |
|---|---|---|---|---|
| RASA `orientado` | sin | 0,31 (0,86) | 0,07 (0,18) | 0,07 (0,15) |
| RASA `orientado` | lejos | 0,29 (0,72) | 0,08 (0,18) | 0,06 (0,16) |
| RASA `orientado` | cerca | 0,18 (0,57) | 0,06 (0,13) | 0,06 (0,13) |
| RASA `orientado` | dentro | 0,55 (0,86) | 0,14 (0,31) | 0,07 (0,15) |
| 585MC `colores` | sin | 0,40 (1,28) | 0,24 (1,69) | 0,22 (1,41) |
| 585MC `colores` | lejos | 0,49 (1,70) | 0,34 (1,30) | 0,32 (1,27) |
| 585MC `colores` | cerca | 0,40 (1,79) | 0,26 (1,30) | 0,24 (1,21) |
| 585MC `colores` | dentro | 0,71 (1,74) | 0,46 (1,73) | 0,57 (1,66) |

Satélite saturado:

| Cámara y método | Haz | `cog` | `ventana` | `gauss` |
|---|---|---|---|---|
| RASA `orientado` | sin | 0,05 | 0,02 | 0,02 |
| RASA `orientado` | dentro | 0,33 | 0,05 | 0,08 |
| 585MC `colores` | sin | 0,06 | 0,03 | 0,03 |
| 585MC `colores` | dentro | 0,21 | 0,20 | 0,22 |

- `actual` da los mismos errores que `orientado` donde ambos detectan. Con el haz lejos no detecta (no lleva el
  arreglo), y dentro del haz solo si está saturado.
- **`cog` es la peor técnica.** La 585MC la publica siempre y la RASA cuando hay saturación; en estas pruebas
  `ventana` es mejor en los dos casos. **No se ha cambiado.** En arcsec el error de la 585MC es pequeño
  (0,4 px = 0,03″); en la RASA saturada dentro del haz es de 0,33 px = 0,6″.
- Estos errores no incluyen el **retraso de la mediana temporal**: con el satélite en movimiento, la posición publicada
  va 2 fotogramas por detrás en la RASA y 1 en la 585MC. Con la velocidad de E1 a E3 son unos 0,9 px en la RASA
  (calculado, no medido).

**Saturación,** mirada en las imágenes en bruto:

| Cámara | Fotogramas saturados marcados | Fotogramas sin saturar marcados |
|---|---|---|
| RASA | 240 de 240 | 0 de 712 |
| 585MC | 252 de 252 | 0 de 977 |

No se han probado casos al borde de la saturación.

**Coste por fotograma** (un proceso, sin lectura de disco, Python):

| Cámara y método | Sin haz | Con haz |
|---|---|---|
| RASA `actual` | 315 ms | 299 ms |
| RASA `orientado` | 530 ms | 1146 ms |
| 585MC `colores` | 1132 ms | 1110 ms |
| 585MC `luminancia` | 1083 ms | 1086 ms |

El objetivo de 100 ms es para la versión en C++, en la que no se ha medido nada.

### Comprobaciones puntuales sin script

Se hicieron con scripts temporales y **no se pueden repetir con un comando**: que el arreglo del haz lejos no cambiaba
el resultado en HY2B y LAGEOS2, y las medidas de brillo y forma en TERRASARX, ALTAIR y (3065, 2008).

### E8. Límite: la punta saturada del haz tapa el satélite

```
python prototypes/python/prototipo_satelite/satelite_orientado.py <PINF>/Celestron/TERRASARX/2026-10-28_18_42_08Z --calientes prototypes/python/prototipo_satelite/pruebas/calientes_rasa.json
```

Serie real TERRASARX, con dos objetos: uno en la punta del haz (x ≈ 3084) y otro unos 42 px a la izquierda. No se sabe
cuál de los dos es TERRASARX.

| Fotogramas | Haz detectado | Qué hace el detector |
|---|---|---|
| 4 a 36 | sí | sigue el objeto de la punta |
| 37 a 64 | no | sigue el objeto de la punta |
| 65 a 69 | sí | deja de verlo; al quinto fallo lo da por perdido |
| 70 a 100 | sí | engancha el objeto de la izquierda y lo publica como medida nueva |

A partir del fotograma 65 la punta del haz satura y el objeto no se distingue ni en la imagen en bruto (revisión visual
de los fotogramas 66, 70, 80 y 100). La información no está en los píxeles: **ningún procesado lo recupera**, y una
cámara en color tampoco si el píxel satura.

- **Comportamiento a decidir:** hoy, si el objeto se pierde y aparece otro, se empieza de cero con él, y en el montaje
  real eso movería el telescopio a otro objeto. La alternativa es mantener la última posición sin medida nueva. No se ha
  cambiado.
- **Pregunta para el ROA:** ¿se puede evitar que la punta sature, con menos exposición o ganancia o atenuando el láser
  antes de la RASA? Eliminar el haz con un filtro no sirve sin más, porque su punta indica dónde está el láser. No se ha
  probado ninguna de las dos cosas.

### E9. Quitar el haz y preferir su punta

Cambios en `satelite_orientado.py` respecto al método medido en E1 a E8:

- El haz se quita con un **top-hat lineal orientado** (segmentos de 9 px, cinco orientaciones alrededor del eje) en
  lugar de restar la mediana a lo largo del eje.
- Solo se toma por haz una región brillante **alargada** (razón de ejes ≥ 1,4), para no deformar el resplandor de una
  estrella (caso ALTAIR de E5).
- Al adquirir, tiene preferencia un objeto a 15 px o menos de la **punta del haz**.

```
python prototypes/python/prototipo_satelite/pruebas/barrido_haz.py <salida.jsonl> --semillas 31 32 33 --modo final
```

255 series con estrellas visibles (repetida el 29/12), satélite a 3 px o menos, K_HAZ = 7. `anterior` es la resta a lo largo del eje, sin exigir región alargada,
sin preferencia por la punta y con el centroide sobre la mediana.

| Método | Detección | Falsas alarmas | Falsas sin satélite | Error mediano |
|---|---|---|---|---|
| `anterior` | 67,9 % | 2,7 % | 7,8 % | 0,89 px |
| actual | 72,7 % | 0 % | 0 % | 0,12 px |

Detección / falsas alarmas (%) según la posición del satélite respecto al haz y el `--laser-snr`:

| Método | Satélite | 8 | 20 | 40 | 75 |
|---|---|---|---|---|---|
| `anterior` | en la punta | 0 / 13 | 0 / 0 | 0 / 1 | 0 / 0 |
| `anterior` | dentro | 75 / 14 | 83 / 0 | 71 / 0 | 44 / 1 |
| `anterior` | cerca | 90 / 18 | 94 / 0 | 98 / 0 | 97 / 0 |
| actual | en la punta | 41 / 0 | 23 / 0 | 0 / 0 | 0 / 0 |
| actual | dentro | 89 / 0 | 75 / 0 | 66 / 0 | 53 / 0 |
| actual | cerca | 94 / 0 | 99 / 0 | 100 / 0 | 99 / 0 |

Con el haz lejos, los dos dan 99 a 100 %.

- **En la punta se detecta poco (41 % como mucho) y con láser 40 o más, nada:** la punta satura (E8).
- El satélite se mueve a 0,4 px/fotograma, así que el error de `anterior` (0,89 px) es sobre todo el retraso de su
  mediana (E10), no la forma de quitar el haz.
- El segmento de 9 px y las cinco orientaciones se eligieron con pruebas exploratorias que **no se pueden repetir**.
  Un segmento de 15 px detectaba más con haz débil, pero con un 38 % de falsas alarmas. `--modo variantes` permite
  repetir una comparación equivalente y **no se ha ejecutado**.
- La preferencia por la punta supone que el objetivo está ahí. Solo se ha visto en pocos casos reales.
- El repositorio tiene **dos detectores de haz**: este y `BeamDetection` de `libs/core` (issue 15, Javier Olvera
  Calderón). Comparados con scripts temporales (**no repetibles**), en sintéticas el de este prototipo sitúa mejor la
  punta, pero el de `libs/core` se validó a 800×600 con 30 px de tolerancia y no se ha reajustado para estas imágenes.
  No se ha probado a usar su región como máscara. Conviene que el equipo se quede con uno.

### E10. Dónde medir el centroide

La detección se sigue haciendo sobre la mediana temporal, pero la posición publicada se mide ahora en el **fotograma
actual** (`centroide="actual"`) y con `ventana` en las dos cámaras. Antes se medía sobre la mediana, que va por detrás
del satélite (apartado E7).

```
python prototypes/python/prototipo_satelite/pruebas/centroide_movimiento.py <informe.md>
```

Repetida el 29/12 con estrellas visibles en la RASA. Error de `ventana` en píxeles reales contra la posición del fotograma actual: mediana (percentil 95).

| Cámara y satélite | Velocidad, px/fotograma | mediana | actual | resta |
|---|---|---|---|---|
| RASA sin saturar | 0 | 0,08 (0,20) | 0,14 (0,33) | 0,91 (4,01) |
| RASA sin saturar | 0,4 | 0,88 (1,11) | 0,15 (0,38) | 0,40 (0,68) |
| RASA sin saturar | 1 | 2,47 (3,42) | 0,12 (0,23) | 0,16 (0,29) |
| RASA saturado | 1 | 2,20 (2,61) | 0,04 (0,10) | 0,08 (0,15) |
| 585MC sin saturar | 0 | 0,24 (0,52) | 0,40 (0,88) | 9,43 (13,02) |
| 585MC sin saturar | 6 | 6,67 (7,24) | 0,38 (0,90) | 15,07 (16,97) |
| 585MC saturado | 6 | 6,70 (6,79) | 0,06 (0,15) | 18,39 (18,72) |

- **Con el satélite quieto, medir en el fotograma actual es algo peor** (hay más ruido que en la mediana). En cuanto se
  mueve, es mucho mejor.
- `resta` (fotograma actual menos los anteriores) se descarta: borra al satélite quieto y en la 585MC se equivoca en
  9 a 23 px.
- La medida no se publica (`centroide_dudoso`) si en el fotograma actual no hay señal (SNR 3) o queda lejos de la
  detección: 6 px, o 3 px dentro del haz, porque quitarlo deja restos que arrastran el centroide. Para objetos grandes
  vale la mitad de su radio.
- A 1 px/fotograma, el satélite de la RASA sin saturar se publica en 36 medidas frente a 252 quieto: la mediana lo
  emborrona y **se deja de detectar**. Cambiar dónde se mide el centroide no arregla eso.

### E11. Coste por fotograma y error, antes y después

```
python prototypes/python/prototipo_satelite/pruebas/centroide_y_coste.py <informe.md> --procesos 10
```

Mismas series que E7. «Antes» son las cifras de E7; «después», el código actual, con E9, E10 y E14 (medido el 29/12 con el PC libre).
Estimar el color no añade coste apreciable a la 585MC.

| Cámara y método | Sin haz antes | Sin haz después | Con haz antes | Con haz después |
|---|---|---|---|---|
| RASA `actual` | 315 ms | 302 ms | 299 ms | 245 ms |
| RASA `orientado` | 530 ms | 470 ms | 1146 ms | 562 ms |
| 585MC `colores` | 1132 ms | 952 ms | 1110 ms | 966 ms |
| 585MC `luminancia` | 1083 ms | 951 ms | 1086 ms | 944 ms |

El error del centroide publicado (satélite quieto, sin haz) pasa a medirse con `ventana`: en la RASA sin saturar,
0,12 px de mediana, y en la 585MC, 0,41 px. Con `actual` estas medianas son mayores que las de `ventana` sobre la
mediana temporal de E7 (0,07 y 0,24), como explica E10.

**Saturación:** se marcan 268 de 276 fotogramas de las series saturadas de la RASA y 288 de 288 de la 585MC, y ninguno
de 842 y 1.155 sin saturar. Los 8 que faltan en la RASA son 4 fotogramas (contados en los dos métodos) cuyo píxel más
alto está entre 218 y 250: no llegan a saturar (comprobación puntual sin script).

Error por técnica con el código actual (29/12, con estrellas visibles en la RASA y el color estimado en la 585MC),
satélite quieto, en píxeles reales: mediana (percentil 95).

| Cámara y método | Haz | Satélite | `cog` | `ventana` | `gauss` |
|---|---|---|---|---|---|
| RASA `orientado` | sin | sin saturar | 0,53 (1,12) | 0,12 (0,29) | 0,12 (0,27) |
| RASA `orientado` | sin | saturado | 0,12 (0,19) | 0,03 (0,06) | 0,04 (0,06) |
| RASA `orientado` | lejos | sin saturar | 0,49 (1,02) | 0,13 (0,28) | 0,12 (0,29) |
| RASA `orientado` | lejos | saturado | 0,08 (0,20) | 0,03 (0,05) | 0,04 (0,09) |
| RASA `orientado` | cerca | sin saturar | 0,51 (1,03) | 0,12 (0,31) | 0,11 (0,28) |
| RASA `orientado` | cerca | saturado | 0,11 (0,21) | 0,04 (0,07) | 0,05 (0,09) |
| RASA `orientado` | dentro | sin saturar | 0,69 (1,44) | 0,18 (0,49) | 0,15 (0,39) |
| RASA `orientado` | dentro | saturado | 0,23 (0,58) | 0,08 (0,14) | 0,10 (0,15) |
| 585MC `colores` | sin | sin saturar | 0,54 (2,41) | 0,41 (2,19) | 0,40 (2,27) |
| 585MC `colores` | sin | saturado | 0,05 (0,12) | 0,04 (0,10) | 0,04 (0,09) |
| 585MC `colores` | lejos | sin saturar | 0,66 (2,51) | 0,50 (2,06) | 0,44 (2,10) |
| 585MC `colores` | lejos | saturado | 0,08 (0,14) | 0,06 (0,11) | 0,05 (0,10) |
| 585MC `colores` | cerca | sin saturar | 0,60 (2,19) | 0,44 (1,86) | 0,41 (1,75) |
| 585MC `colores` | cerca | saturado | 0,06 (0,13) | 0,05 (0,10) | 0,04 (0,08) |
| 585MC `colores` | dentro | sin saturar | 0,71 (3,05) | 0,63 (3,15) | 0,61 (2,98) |
| 585MC `colores` | dentro | saturado | 0,10 (0,21) | 0,08 (0,17) | 0,09 (0,15) |
| 585MC `colores` | en la punta | sin saturar | 0,76 (2,70) | 0,58 (2,80) | 0,57 (2,75) |
| 585MC `colores` | en la punta | saturado | 0,09 (0,23) | 0,08 (0,17) | 0,10 (0,17) |

- `cog` es la peor en la mediana del error en todas las filas.
- `ventana` y `gauss` se diferencian en centésimas de píxel y ninguna gana siempre.
- En la 585MC con el satélite dentro del haz, el percentil 95 sube frente a la medida anterior (de 1,86 a 3,15 px con
  `ventana`), pero ahora se miden 144 fotogramas de 144 y antes 108.

La escala, el giro y el espejo de cada cámara se leen ahora de `config/calibration.json`. El centro de búsqueda de la
RASA (3060, 2110) sigue siendo una estimación propia.

### E12. Series reales de la RASA con el código actual

```
python prototypes/python/prototipo_satelite/satelite_orientado.py <PINF>/Celestron/<serie> --calientes prototypes/python/prototipo_satelite/pruebas/calientes_rasa.json
```

50 fotogramas por serie, salvo TERRASARX (101). No hay posición verdadera: solo indica si sigue o pierde el objeto.

| Serie | Resultado |
|---|---|
| `HY2B/2026-10-28_18_56_40Z` | lo sigue del fotograma 4 al 49, sin saltos |
| `LAGEOS2/2026-10-28_19_42_57Z` | lo sigue del 4 al 33, lo pierde en el 34 y no lo recupera; luego hay candidatos sueltos sin confirmar |
| `STAR_ALTAIR/2026-10-28_19_18_39Z` | lo sigue del 4 al 44 (inestable del 38 al 40), lo pierde en el 45 y no lo recupera |
| `TERRASARX/2026-10-28_18_42_08Z` | salta a otro objeto en el 70 (E8) |

Comparado con el detector anterior a estos cambios (commit `3dbb44c`), mismo mapa de calientes:

- **Las pérdidas no las causan los cambios nuevos:** las dos versiones pierden el objeto casi en el mismo fotograma
  (LAGEOS2 en el 33 antes y el 34 ahora; ALTAIR en el 44 y el 45).
- **ALTAIR ha mejorado:** ahora sigue la estrella brillante (3057, 2113); antes seguía un punto pequeño en
  (3110, 2054), el fallo anotado en E5. En el fotograma 40 no se ve nada en la imagen, ni la estrella ni las demás
  (causa sin comprobar).
- **LAGEOS2:** desde el fotograma 31, aproximadamente, la punta del haz pasa por encima del objeto, que es muy tenue y
  a simple vista no se distingue (revisión sobre recortes ampliados).

### E13. Temblor del centroide en series reales de la RASA

```
python prototypes/python/prototipo_satelite/pruebas/temblor_centroide.py <PINF> <informe.md>
```

18 series PNG o FIT (satélites y estrellas), 777 medidas publicadas a la vez por las dos variantes. No hay posición
verdadera. Píxeles: mediana (percentil 95).

| Medida | Sobre la mediana temporal | Sobre el fotograma actual | Series en que tiembla menos la mediana |
|---|---|---|---|
| Distancia entre fotogramas seguidos | 0,12 (0,49) | 0,41 (1,30) | 18 de 18 |
| Ruido, 2.ª diferencia, fotogramas seguidos | 0,05 (0,27) | 0,27 (0,91) | 17 de 18 |
| Ruido, 2.ª diferencia, separados 5 | 0,24 (0,77) | 0,38 (1,11) | 16 de 18 |

- **En fotos reales, medir en el fotograma actual tiembla más.** La última fila es la comparación justa: las dos
  primeras favorecen a la mediana, que comparte fotogramas entre posiciones seguidas.
- El temblor no dice nada del retraso. La mediana va 2 fotogramas por detrás, así que importa la velocidad del objeto en
  la imagen. Medida con las posiciones de E5 en las series de satélite (recta ajustada a tramos de 20 fotogramas, 191
  tramos): **mediana 0,05 px/fotograma, percentil 95 0,18**.

```
python prototypes/python/prototipo_satelite/pruebas/velocidad_imagen.py <salida de E5>/registro <informe.md>
```

- A esa velocidad el retraso de la mediana es de unos 0,1 px (0,36 px en el percentil 95), y en sintéticas los dos
  errores son parecidos entre 0 y 0,1 px/fotograma (E10). Como además tiembla menos, **en la RASA los datos reales
  favorecen medir sobre la mediana**. No se ha cambiado: en la 585MC, con objetos más rápidos en píxeles, el fotograma
  actual es claramente mejor, y la velocidad en la 585MC real no se ha medido.

**Decisión (revisión del PR, 29/12): se mide en el fotograma actual.** El temblor en la RASA es de 0,27 px de mediana,
frente a 0,05 px midiendo sobre la mediana temporal. 0,27 px son unos 0,5″, insignificante frente a los 73″ del C-SPAD,
mientras que el retraso de la mediana crece justo cuando el satélite se mueve o la montura corrige. Si hace falta
suavizar, se hará en el núcleo, con un filtro de retraso conocido, y no dentro del detector.

### E14. Color del láser estimado en cada fotograma (585MC)

**Fallo que no se veía.** `colores` separa satélite y láser suponiendo para el láser un color fijo, R/G 0,10 y B/G 0,20,
y el generador ponía 0,05 en los dos. Al variar el color del haz (apartado 4), y también con el color fijo del generador
y el satélite en la punta, el haz mal restado desplaza la medida o la inventa: en la punta, unos 12 px de desviación,
por encima de la tolerancia de 10 px. Con el color verdadero puesto a mano desaparecen las falsas alarmas (comprobación
puntual sin script).

**Cambio.** `satelite_585.py` estima R/G y B/G en los píxeles del haz detectado, por regresión frente al verde con
recorte de atípicos. Si no hay haz o la estimación sale fuera de −0,02 a 0,45, usa el color fijo. `--color-laser` sigue
permitiendo fijarlo.

```
python prototypes/python/prototipo_satelite/pruebas/bateria_sinteticas.py <carpeta_salida> --camaras 585MC --haz-variable --procesos 5
python prototypes/python/prototipo_satelite/pruebas/bateria_sinteticas.py <carpeta_salida> --camaras 585MC --procesos 5
```

270 series cada una. `colores_fijo` es el mismo detector sin estimar el color, sobre las mismas imágenes. Detección /
falsas alarmas (%):

| Posición del haz | Color variable: `colores_fijo` | Color variable: `colores` | Color variable: `luminancia` | Color fijo: `colores` |
|---|---|---|---|---|
| sin haz | 96,3 / 0 | 96,3 / 0 | 96,3 / 0 | 96,3 / 0 |
| lejos | 96,2 / 3,3 | 96,2 / 0 | 95,2 / 0 | 97,2 / 0 |
| cerca | 95,6 / 4,5 | 95,6 / 0 | 94,2 / 0 | 95,7 / 0 |
| dentro | 78,0 / 7,2 | 79,6 / 0 | 0 / 16,9 | 82,2 / 0 |
| en la punta | 57,4 / 14,9 | 80,5 / 0 | 0 / 10,2 | 83,1 / 0,1 |
| **total** | **84,7 / 6,0** | **89,6 / 0** | **57,1 / 5,4** | **90,9 / 0** |

Con color fijo, el `colores` anterior daba 78,6 / 2,4 (E1): 60,2 / 0,1 dentro y 51,3 / 11,9 en la punta.

**En fotos reales** (`pruebas/color_real.py <PINF> <informe.md>`, 17 series PNG o FIT de la 585MC): el color fijo y el
estimado publican el mismo número de fotogramas y las mismas posiciones en las 17. No empeora nada, pero **tampoco
demuestra la mejora**: no hay posición verdadera. La estimación se usó en HY2B (0,04 / 0,18), LAGEOS2 (0,07 / 0,21),
STARLETTE (0,01 / 0,09) y dos series de SALM (0,22 / 0,39 y 0,26 / 0,42). En TERRASARX, con haz en 91 fotogramas,
siempre se rechazó y se usó el color fijo. Esos valores no se han verificado, y algunos B/G quedan por encima del 0,35
del rango sintético.

## 6. Cómo usar los métodos elegidos

```
python prototypes/python/prototipo_satelite/satelite_orientado.py <serie> --calientes prototypes/python/prototipo_satelite/pruebas/calientes_rasa.json
python prototypes/python/prototipo_satelite/satelite_585.py <serie>
python prototypes/python/prototipo_satelite/test_satelite_estatico.py
python prototypes/python/prototipo_satelite/test_satelite_orientado.py
python prototypes/python/prototipo_satelite/test_satelite_585.py
```

`<serie>` puede ser una carpeta o un fichero PNG, FIT o AVI.

## 7. Límites y trabajo pendiente

- Sin posiciones reales no se puede medir el acierto ni el error de centroide en fotos reales.
- Las sintéticas no tienen nubes, píxeles calientes, maniobras ni cambios de seeing, y su haz es más regular que el
  real. En las de E1 a E3 las estrellas no llegan a medirse; las actuales sí lo permiten, pero **la detección de maniobras no
  está probada** todavía.
- Sin solución: un objeto en la punta saturada del haz (caso TERRASARX, E8).
- `mascara_haz` puede tomar por haz una zona del cielo sin láser y borrar el objeto (fotograma 32 de STAR_DENEB, E5).
- Pendiente para la issue 20 (núcleo en C++): elegir entre los dos detectores de haz (este prototipo y `libs/core`) y
  reducir el coste por fotograma.
- El color del haz de la 585MC no se ha medido en fotos reales; hace falta una toma del láser sin satélite ni estrellas.
- Preguntas para el ROA: [preguntas.md](../preguntas.md).
- Recortes de las fotos reales de la RASA con las detecciones marcadas: zona de búsqueda de 1000 × 1000 px, con el contraste realzado y, en los vídeos, 1 de cada 10 fotogramas (Drive, requiere permiso de acceso): **[RECORTES](https://drive.google.com/drive/folders/1YVI0_M5m1hy-RjaRnKVQ0g6eqG8RBjq6?usp=drive_link)**.

## 8. Problemas conocidos (revisión del 27/12)

Las cifras de las tablas se mantienen como se obtuvieron.

**Decisión (27/12):** se sube el prototipo tal como está, como solución usable pero mejorable. Queda para después
calibrar las estrellas sintéticas con las de las fotos reales y repetir E1 a E3, y repetir E5 con el script actual.

### Corregidos el 27/12

- **`satelite_orientado.py` no llevaba el arreglo del haz lejos** con el que se midió en E2 y E3. Ya lo lleva. En
  sintéticas (SNR 10, semilla 102, satélite centrado, fotogramas 12 a 19) pasa de 0 a 8 de 8 confirmados con el haz
  lejos, y sin haz, cerca, dentro y lejos da fotograma a fotograma lo mismo que el método medido en E3. En el último
  fotograma de las 19 series reales de una copia parcial local no cambia nada. No se ha repetido E5.
- **La corrección de E1 por E2 afirmaba más de lo demostrado.** Se ha reescrito la nota de E1.

- **Las sintéticas de la RASA casi no tenían estrellas visibles** y `--saturate` no saturaba. El generador ya lo hace
  (apartado 4) y el desplazamiento del campo sale (−52, 36), el que se le pide. **E1 a E3 no se han repetido.** Con
  estrellas visibles, sin el arreglo del haz lejos aparecen campos falsos como (−5, −6) con cielo brillante; con
  `posiciones_sin_haz` salen bien en las dos series probadas (SNR 10, semillas 102 y 2, 6 fotogramas, `--sky-bg 45`;
  comprobación puntual sin script).
- **Reproducibilidad:** E4 ya no necesita pisar el mapa (`--calientes`); E6 documenta `--salida` sobre una copia; al
  cambiar código u opciones ya no se reutilizan resultados guardados.
- **Opción 8 del menú:** admite la carpeta `CapObj` y da un error si no encuentra series.
- **Menú y batería** puntúan ya la 585MC con 10 px, 30 fotogramas y desde el 12.
- **Conclusiones más débiles de lo escrito** (`resta`, `combinado`, umbral de `orientado`, E4 y E5): reescritas en el
  apartado 1 y en cada prueba. No se han hecho las medidas que faltan.

### Sin corregir

- La cifra de 396 confirmaciones de E6 no tiene script.
- `combinado` no se ha medido con el satélite descentrado; `adaptado`, `dog` y `resta` no han recibido umbral dentro del
  haz.
- Falta repetir E2 y E3 con las sintéticas con estrellas visibles (usan la variante de convolución, no el método
  elegido).
