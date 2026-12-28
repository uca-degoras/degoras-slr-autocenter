# Detección y centroide del satélite: métodos probados y cómo repetir las pruebas

- **Issue:** #27 (Plan #14)
- **Fecha:** 2026-12-26
- **Estado:** en desarrollo
- **Pruebas anteriores del detector base:** [2026-12-23_pruebas_satelite_estatico.md](2026-12-23_pruebas_satelite_estatico.md)

## 1. Decisión

| Cámara | Método | Decisión | Motivo | Prueba |
|---|---|---|---|---|
| 585MC | `colores` | **Elegido** | 90 % de detección sin falsas alarmas en sintéticas | E1 |
| 585MC | `luminancia` | Referencia | Menos detección (75 %) y con falsas alarmas (5 %). En fotos reales da casi lo mismo que `colores` | E1, E4 |
| RASA | `orientado`, SNR 7 en el haz | **Elegido, en desarrollo** | En sintéticas antiguas (casi sin estrellas visibles, apartado 8), más detección y menos falsas alarmas que `actual`, con el umbral elegido en E3 sobre las mismas series que lo puntúan. Falla con el objeto en la punta saturada del haz. En fotos reales no se puede medir el acierto | E3, E5, E8, E9 |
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
| Imagen | fotograma actual | **Elegida** | Sin el retraso de la mediana con el satélite en movimiento. Algo peor si está quieto | E10 |
| Imagen | mediana temporal | Descartada para medir (sigue para detectar) | Va por detrás del satélite: 0,9 a 6,7 px según velocidad | E10 |
| Imagen | resta de fotogramas | Descartada | Borra al satélite quieto y en la 585MC yerra 10 a 23 px | E10 |

**«Elegido» no significa resuelto.** En fotos reales no hay posición verdadera, así que la elección de la RASA se apoya
en sintéticas.

**Atención:** las cifras sintéticas de la RASA, incluidas las de E9 a E11 (top-hat y centroide), se obtuvieron casi sin
estrellas visibles. El generador ya está corregido, pero las pruebas no se han repetido: ver el
[apartado 8](#8-problemas-conocidos-revisión-del-2712). Las sintéticas de la 585MC no tienen ninguna estrella.

## 2. Ficheros

En `prototypes/python/prototipo_satelite/`:

| Fichero | Qué es |
|---|---|
| `satelite_orientado.py` | Método elegido para la RASA |
| `satelite_585.py` | Método elegido para la 585MC (`colores`) |
| `satelite_estatico.py` | Detector base y lector de PNG, FIT y AVI |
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
`punta`). Para repetirlas tal cual hay que usar el código del commit `fd16b05`; con el actual salen otras series.
**Las de E9 a E11 también son sin estrellas visibles:** se repiten con el commit `fd16d14`. Las sintéticas de la 585MC
no tienen estrellas (`--num-stars 0`), ni antes ni ahora.

La verdad de cada fotograma queda en `salida/ground_truth.json`. En la 585MC se usa `--camera 585MC`,
`--satellite-pos 1968 1140`, `--satellite-vel 2 -1`, `--num-stars 0` y `--laser-snr 60`; los desplazamientos del haz
son (450, −200) cerca, (0, −200) dentro y (900, −200) lejos.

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

255 series, satélite a 3 px o menos, K_HAZ = 7. `anterior` es la resta a lo largo del eje, sin exigir región alargada,
sin preferencia por la punta y con el centroide sobre la mediana.

| Método | Detección | Falsas alarmas | Falsas sin satélite | Error mediano |
|---|---|---|---|---|
| `anterior` | 68,5 % | 2,8 % | 8,3 % | 0,89 px |
| actual | 72,4 % | 0 % | 0 % | 0,12 px |

Detección / falsas alarmas (%) según la posición del satélite respecto al haz y el `--laser-snr`:

| Método | Satélite | 8 | 20 | 40 | 75 |
|---|---|---|---|---|---|
| `anterior` | en la punta | 0 / 17 | 0 / 2 | 0 / 0 | 0 / 0 |
| `anterior` | dentro | 77 / 9 | 87 / 1 | 56 / 0 | 51 / 0 |
| `anterior` | cerca | 89 / 20 | 100 / 0 | 100 / 0 | 98 / 0 |
| actual | en la punta | 35 / 0 | 18 / 0 | 0 / 0 | 0 / 0 |
| actual | dentro | 88 / 0 | 80 / 0 | 66 / 0 | 49 / 0 |
| actual | cerca | 96 / 0 | 100 / 0 | 100 / 0 | 100 / 0 |

Con el haz lejos, los dos dan 99 a 100 %.

- **En la punta se detecta poco (35 % como mucho) y con láser 40 o más, nada:** la punta satura (E8).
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

Error de `ventana` en píxeles reales contra la posición del fotograma actual: mediana (percentil 95).

| Cámara y satélite | Velocidad, px/fotograma | mediana | actual | resta |
|---|---|---|---|---|
| RASA sin saturar | 0 | 0,08 (0,19) | 0,15 (0,36) | 1,19 (4,97) |
| RASA sin saturar | 0,4 | 0,90 (1,13) | 0,15 (0,46) | 0,42 (0,85) |
| RASA sin saturar | 1 | 2,33 (3,44) | 0,11 (0,21) | 0,17 (0,34) |
| RASA saturado | 1 | 2,26 (2,63) | 0,04 (0,09) | 0,08 (0,16) |
| 585MC sin saturar | 0 | 0,25 (0,69) | 0,43 (1,18) | 9,73 (13,02) |
| 585MC sin saturar | 6 | 6,68 (7,24) | 0,41 (1,74) | 14,81 (16,56) |
| 585MC saturado | 6 | 6,70 (6,76) | 0,07 (0,39) | 18,36 (18,62) |

- **Con el satélite quieto, medir en el fotograma actual es algo peor** (hay más ruido que en la mediana). En cuanto se
  mueve, es mucho mejor.
- `resta` (fotograma actual menos los anteriores) se descarta: borra al satélite quieto y en la 585MC se equivoca en
  10 a 23 px.
- La medida no se publica (`centroide_dudoso`) si en el fotograma actual no hay señal (SNR 3) o queda lejos de la
  detección: 6 px, o 3 px dentro del haz, porque quitarlo deja restos que arrastran el centroide. Para objetos grandes
  vale la mitad de su radio.
- A 1 px/fotograma, el satélite de la RASA sin saturar se publica en 47 medidas frente a 252 quieto: la mediana lo
  emborrona y **se deja de detectar**. Cambiar dónde se mide el centroide no arregla eso.

### E11. Coste por fotograma y error, antes y después

```
python prototypes/python/prototipo_satelite/pruebas/centroide_y_coste.py <informe.md> --procesos 10
```

Mismas series que E7. «Antes» son las cifras de E7; «después», el código actual, con E9 y E10.

| Cámara y método | Sin haz antes | Sin haz después | Con haz antes | Con haz después |
|---|---|---|---|---|
| RASA `actual` | 315 ms | 313 ms | 299 ms | 245 ms |
| RASA `orientado` | 530 ms | 481 ms | 1146 ms | 578 ms |
| 585MC `colores` | 1132 ms | 971 ms | 1110 ms | 972 ms |
| 585MC `luminancia` | 1083 ms | 961 ms | 1086 ms | 962 ms |

El error del centroide publicado (satélite quieto, sin haz) pasa a medirse con `ventana`: en la RASA sin saturar,
0,13 px de mediana, y en la 585MC, 0,41 px. Con `actual` estas medianas son mayores que las de `ventana` sobre la
mediana temporal de E7 (0,07 y 0,24), como explica E10. La saturación se marca en 240 de 240 y 252 de 252
fotogramas saturados, y en ninguno de 705 y 977 sin saturar.

Error por técnica con el código actual, satélite quieto, en píxeles reales: mediana (percentil 95).

| Cámara y método | Haz | Satélite | `cog` | `ventana` | `gauss` |
|---|---|---|---|---|---|
| RASA `orientado` | sin | sin saturar | 0,55 (1,24) | 0,13 (0,31) | 0,11 (0,35) |
| RASA `orientado` | sin | saturado | 0,09 (0,21) | 0,04 (0,07) | 0,04 (0,06) |
| RASA `orientado` | lejos | sin saturar | 0,51 (1,13) | 0,14 (0,34) | 0,11 (0,31) |
| RASA `orientado` | lejos | saturado | 0,10 (0,18) | 0,04 (0,08) | 0,04 (0,10) |
| RASA `orientado` | cerca | sin saturar | 0,46 (1,18) | 0,13 (0,27) | 0,11 (0,26) |
| RASA `orientado` | cerca | saturado | 0,09 (0,20) | 0,03 (0,06) | 0,05 (0,08) |
| RASA `orientado` | dentro | sin saturar | 0,71 (1,40) | 0,19 (0,40) | 0,17 (0,34) |
| RASA `orientado` | dentro | saturado | 0,27 (0,45) | 0,08 (0,14) | 0,10 (0,16) |
| 585MC `colores` | sin | sin saturar | 0,54 (2,41) | 0,41 (2,19) | 0,40 (2,27) |
| 585MC `colores` | sin | saturado | 0,05 (0,12) | 0,04 (0,10) | 0,04 (0,09) |
| 585MC `colores` | lejos | sin saturar | 0,66 (2,51) | 0,50 (2,06) | 0,44 (2,10) |
| 585MC `colores` | lejos | saturado | 0,08 (0,14) | 0,06 (0,11) | 0,05 (0,10) |
| 585MC `colores` | cerca | sin saturar | 0,60 (2,19) | 0,44 (1,86) | 0,41 (1,75) |
| 585MC `colores` | cerca | saturado | 0,06 (0,13) | 0,05 (0,10) | 0,04 (0,08) |
| 585MC `colores` | dentro | sin saturar | 0,83 (2,30) | 0,73 (1,86) | 0,68 (1,88) |
| 585MC `colores` | dentro | saturado | 0,26 (0,40) | 0,23 (0,32) | 0,19 (0,29) |

- `cog` es la peor en la mediana del error en todas las filas.
- `ventana` y `gauss` se diferencian en centésimas de píxel y ninguna gana siempre.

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

No se ha investigado por qué se pierde en LAGEOS2 y ALTAIR.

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
- Falta repetir E1 a E3 y E9 a E11 con las sintéticas con estrellas visibles, y E5 con el script actual.
