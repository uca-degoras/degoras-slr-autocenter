# Pruebas del detector de satélite `satelite_estatico.py`

- **Fecha:** 2026-12-23 · **Issue:** #27 (Plan #14)
- **Código probado:** `prototypes/python/prototipo_satelite/satelite_estatico.py`, tal como está en el commit `35b94b0`.
- **Alcance:** solo la cámara **RASA** (monocroma). El detector no trata la cámara receptora 585MC.

## Resumen

| Prueba | Datos | Resultado |
|---|---|---|
| Pruebas automáticas | sintéticos pequeños (1600×1200) | 7 de 7 correctas |
| Error de centroide | sintéticos pequeños, satélite quieto, sin haz | mediana 0,016–0,074 px (centroide con ventana) |
| Batería de escenarios | sintéticos 6248×4176, satélite SNR 2,6–4 | **ningún satélite detectado**, 0 falsos positivos |
| Sensibilidad sin haz | sintéticos 6248×4176 | irregular con SNR 6, casi completa con SNR 8, completa con SNR 10 |
| Sensibilidad con haz | sintéticos 6248×4176 | 4 de 33 con SNR 10, 23 de 33 con SNR 15 |
| Fotos reales | 17 series RASA del ROA | confirma las 10 series de estrellas y 2 de satélite; sin verdad terreno |

## Cómo leer los resultados

- **SNR:** altura del pico del satélite sobre el fondo, dividida por el ruido del fondo.
- **Estados:** `buscando` (nada), `confirmando` (hay un candidato), `siguiendo` (detección confirmada).
- El detector hace la mediana de los últimos fotogramas (mínimo 3) y exige 3 detecciones seguidas. Por eso la primera
  confirmación posible es el **quinto fotograma**.
- **Acierto** (en sintéticos): estado `siguiendo` y error de 3 px como máximo. **Falso:** `siguiendo` sin cumplirlo. Se
  cuenta desde el quinto fotograma.

Todos los comandos se ejecutan desde la raíz del repositorio.

## 1. Pruebas automáticas

```powershell
python prototypes/python/prototipo_satelite/test_satelite_estatico.py
```

**Imágenes usadas:** se generan en memoria, no se guardan. Son de 1600×1200, fondo 20 ADU con ruido 4 ADU, estrellas en
trazo que se desplazan (60, −22) px por fotograma, haz láser que entra por abajo y un píxel caliente.

| Prueba | Qué comprueba |
|---|---|
| Satélite tenue con estrellas y haz | lo sigue con error menor de 0,5 px y ve el haz |
| Sin satélite (3 semillas) | nunca confirma nada |
| Sin haz | no marca haz |
| Objetivo grande y saturado | lo detecta y lo marca como saturado |
| Maniobra de la montura | pasa a `inestable`, conserva el último valor y se recupera |
| Campo quieto | avisa de que el candidato puede ser una estrella |
| Signos del desvío | derecha y arriba dan desvíos positivos |

**Resultado:** 7 de 7 correctas.

## 2. Error de centroide

```powershell
python prototypes/python/prototipo_satelite/test_satelite_estatico.py errores
```

**Imágenes usadas:** las mismas que en el apartado 1, sin haz, 30 ensayos por cada flujo del satélite.

Error en píxeles (mediana / percentil 95):

| Flujo (ADU) | Detectados | Centro de gravedad | Ventana | Ajuste gaussiano |
|---|---|---|---|---|
| 150 | 30/30 | 0,244 / 0,564 | 0,042 / 0,089 | 0,033 / 0,070 |
| 250 | 30/30 | 0,159 / 0,286 | 0,029 / 0,064 | 0,027 / 0,045 |
| 500 | 30/30 | 0,084 / 0,142 | 0,016 / 0,032 | 0,012 / 0,024 |
| 1500 | 30/30 | 0,046 / 0,089 | 0,074 / 0,089 | 0,129 / 0,148 |

Con el flujo más alto, donde el objetivo satura, el centro de gravedad es el mejor. El detector publica el centroide con
ventana, y el centro de gravedad cuando hay saturación.

Estas cifras son de un satélite **inmóvil**. En los apartados 3 y 4, con el satélite moviéndose despacio, el error es de
alrededor de 1 px.

## 3. Batería de escenarios sintéticos

**Imágenes usadas:** seis series a 6248×4176 en `data/sinteticas_6248`, con el satélite cerca del centro (3060, 2110),
haz láser en cono con la punta en (3070, 2155) y estrellas que se desplazan.

| Escenario | Fotogramas | SNR satélite | Qué tiene de particular |
|---|---|---|---|
| 01 | 12 | 2,6 | campo denso, estrella saturada |
| 02 | 15 | 3,5 | estrellas en trazo, haz intermitente |
| 03 | 15 | 4,0 | satélite rápido, mal seeing |
| 04 | 10 | sin satélite | control de falsos positivos |
| 05 | 12 | 2,8 | cielo brillante (luna) |
| 09 | 12 | 3,3 | campo muy denso y lento |

Generación (PowerShell). La opción `--field-vel`, que mueve las estrellas, está en `generar_sinteticas_new.py`:

```powershell
$G = "prototypes/python/prototipo_satelite/pruebas/generar_sinteticas_new.py"
$D = "data/sinteticas_6248"
$C = "--camera","RASA","--satellite-pos","3060","2110","--laser-beam","--beam-tip","3070","2155","--beam-angle","90"
python $G @C --num-frames 12 --num-stars 2986 --field-vel 60 -22 --satellite-snr 2.6 --satellite-vel 2.5 -1.8 --laser-snr 90 --beam-jitter 2.5 --saturate --seed 101 --out-dir $D/01_rasa_tenue_campo_denso_laser
python $G @C --num-frames 15 --num-stars 1991 --field-vel -52 36 --star-trail-px 22 --satellite-snr 3.5 --satellite-vel 0.4 -0.2 --laser-snr 75 --beam-prob 0.7 --saturate --seed 102 --out-dir $D/02_rasa_seguimiento_estrellas_trazo
python $G @C --num-frames 15 --num-stars 1493 --field-vel -2 -25 --seeing 4.5 --satellite-snr 4.0 --satellite-vel 14 -9 --laser-snr 80 --beam-jitter 4.0 --seed 103 --out-dir $D/03_rasa_satelite_rapido_mal_seeing
python $G @C --num-frames 10 --num-stars 2488 --field-vel 27 20 --star-trail-px 12 --satellite-snr 0 --laser-snr 80 --beam-prob 0.8 --saturate --seed 104 --out-dir $D/04_rasa_sin_satelite_control_fp
python $G @C --num-frames 12 --num-stars 1244 --field-vel 68 -71 --sky-bg 110 --satellite-snr 2.8 --satellite-vel -3.2 2.1 --laser-snr 60 --beam-prob 0.8 --seed 105 --out-dir $D/05_rasa_cielo_brillante_luna
python $G @C --num-frames 12 --num-stars 1659 --field-vel 5.5 -2.4 --seeing 3.8 --satellite-snr 3.3 --satellite-vel 0.6 0.3 --laser-snr 85 --beam-spread 0.35 --saturate --seed 106 --out-dir $D/09_rasa_2k_ultra_denso_lento
python prototypes/python/prototipo_satelite/evaluar_sinteticas.py data/sinteticas_6248
```

| Escenario | Aciertos | Falsos | Haz correcto |
|---|---|---|---|
| 01 | 0/8 | 0/8 | 8/8 |
| 02 | 0/11 | 0/11 | 11/11 |
| 03 | 0/11 | 0/11 | 11/11 |
| 04 | — | 0/6 | 6/6 |
| 05 | 0/8 | 0/8 | 8/8 |
| 09 | 0/8 | 0/8 | 8/8 |

**Resultado:** con SNR entre 2,6 y 4 el detector no encuentra el satélite. No da falsos positivos y acierta siempre si
hay haz.

## 4. Sensibilidad: ¿a partir de qué brillo detecta?

**Imágenes usadas:** el escenario 02 sin `--beam-prob` salvo en las series con haz, cambiando el SNR del satélite y la
semilla (que cambia el ruido y las estrellas). 15 fotogramas por serie, 11 evaluados.

**Resumen** (aciertos sobre fotogramas evaluados; las dos tablas siguientes dan el detalle):

| SNR del satélite | Sin haz | Con haz en la imagen |
|---|---|---|
| 2,6–4 | no detecta (con 3,5: 0 de 11) | no detecta (batería del apartado 3) |
| 6 | irregular (de 1 a 10 de 11) | 0 de 33 |
| 8 | bien (de 9 a 11 de 11) | no probado |
| 10 | 11 de 11 (una sola semilla) | 4 de 33 |
| 15 | no probado | 23 de 33 |

El detector funciona con satélites brillantes (SNR 8 o más) y sin haz.

**Sin haz** (sin `--laser-beam`):

| SNR | Semilla | Aciertos | Error mediano (px) |
|---|---|---|---|
| 3,5 | 102 | 0/11 | — |
| 6 | 102 / 1 / 2 / 3 | 1, 10, 8 y 8 de 11 | 0,85–1,09 |
| 8 | 102 / 1 / 2 / 3 | 9, 11, 11 y 11 de 11 | 0,84–1,06 |
| 10 | 102 | 11/11 | 0,89 |

**Con haz** (`--laser-snr 75 --beam-prob 0.7`, semillas 102, 1 y 2):

| SNR | Aciertos |
|---|---|
| 6 | 0/33 |
| 10 | 4/33 (los 4 con la semilla 102) |
| 15 | 23/33 |

No hubo falsos positivos en ninguna serie.

**Conclusiones:**

- El haz empeora mucho la detección, aunque el satélite queda 45 px por encima de la punta del cono, no dentro de él.
  La causa probable es que el haz sube el ruido estimado en su zona y con él el umbral.
- Cerca de SNR 6 el resultado depende mucho de cada realización del ruido: una sola serie no basta para juzgarlo.

## 5. Fotos reales del ROA

**Imágenes usadas:** las 17 series de `CopiaParcialDisco/Celestron/CapObj` (fuera del repositorio). Cámara ZWO
ASI2600MM Pro, 6248×4176, RAW8, 100 ms de exposición, `Flip = Horizon`, **5 fotogramas por serie**. Se usó el mapa de
píxeles calientes `output/calientes_rasa.json`.

No hay verdad terreno: que una serie quede confirmada no demuestra que la posición sea correcta. Con 5 fotogramas solo
el último puede confirmarse. Las posiciones son del último fotograma, en píxeles.

### Series de estrellas (la estrella centrada hace de objetivo)

| Serie | Fecha y hora (UTC) | Ganancia | Estado final | Posición (x, y) | SNR | Saturada | Haz marcado |
|---|---|---|---|---|---|---|---|
| ALTAIR | 28/10 19:18:05 | 500 | siguiendo | 3056,8 · 2113,5 | 107 | sí | no |
| ALTAIR | 28/10 19:18:39 | 606 | siguiendo | 3058,0 · 2115,1 | 30 | sí | no |
| FK5 1481 | 28/10 19:30:05 | 530 | siguiendo | 3045,1 · 2114,7 | 232 | sí | no |
| FK5 1481 | 28/10 19:30:32 | 559 | siguiendo | 3045,5 · 2113,6 | 163 | sí | no |
| FK5 838 | 05/11 22:39:30 | 574 | siguiendo | 3050,3 · 2073,7 | 119 | sí | no |
| MATAR | 28/10 19:24:42 | 606 | siguiendo | 3062,0 · 2114,0 | 73 | sí | no |
| POLARIS | 28/10 18:36:50 | 535 | siguiendo | 3040,2 · 2111,1 | 131 | sí | no |
| SALM | 05/11 22:20:51 | 540 | siguiendo | 3067,9 · 2101,8 | 231 | sí | no |
| SALM | 05/11 22:25:16 | 527 | siguiendo | 3067,4 · 2103,5 | 71 | sí | sí |
| SALM | 05/11 22:26:04 | 527 | siguiendo | 3067,0 · 2104,8 | 73 | sí | sí |

En las diez el detector avisa de `campo_quieto`: las estrellas no se mueven y la mediana no las borra. Falta comprobar
si el haz marcado en las dos series de SALM existe.

### Series de satélites

| Serie | Fecha y hora (UTC) | Ganancia | Estado final | Posición (x, y) | SNR | Haz marcado |
|---|---|---|---|---|---|---|
| TERRASARX | 28/10 18:42:08 | 535 | **siguiendo** (saturado) | 3037,7 · 2068,8 | 22 | sí |
| LAGEOS2 | 28/10 19:42:57 | 475 | **siguiendo** | 3057,4 · 2077,1 | 10 | sí |
| LAGEOS2 | 28/10 19:43:17 | 475 | confirmando (sin confirmar) | 2839,0 · 2001,1 | 10 | sí |
| ETALON2 | 28/10 18:11:17 | 480 | confirmando (sin confirmar) | 3056,8 · 2111,5 | 8 | no |
| BEACONC | 28/10 18:22:51 | 517 | buscando | — | — | sí |
| HY2B | 28/10 18:56:40 | 420 | buscando | — | — | sí |
| STARLETTE | 28/10 18:28:15 | 483 | buscando | — | — | no |

El candidato de LAGEOS2 19:43:17 está a unos 220 px de donde aparece en la serie anterior, así que probablemente es
ruido.

## 6. Experimento aparte: restar la media local (no está en el código)

Para reducir el efecto del haz se probó a restar a cada imagen su media local antes de detectar (la función `boxMean`
de `libs/dpot`, reproducida en Python con `scipy.ndimage.uniform_filter`). Se hizo con un script temporal que no está
en el repositorio; `satelite_estatico.py` **no** incluye este filtro.

Series con haz del apartado 4:

| SNR | Sin filtro | Caja de radio 30 px | Caja de radio 10 px |
|---|---|---|---|
| 6 | 0/33 | 9/33 | 18/33 |
| 10 | 4/33 | 33/33 | 33/33 |
| 15 | 23/33 | 33/33 | 33/33 |

Con un error similar (0,8–1,0 px). Estas series no incluían un control sin satélite: el apartado 7 muestra que la
caja de radio 10 sí da falsos positivos.

## 7. Comparación según la posición del haz (no está en el código)

- **Fecha:** 2026-12-24
- **Imágenes usadas:** sintéticos 6248×4176 de `generar_sinteticas_new.py`, 30 fotogramas por serie, semillas 102, 1
  y 2. Satélite en (3060, 2110) moviéndose (0,4, −0,2) px por fotograma; 1991 estrellas con `--field-vel -52 36`,
  `--star-trail-px 22` y `--saturate`. Haz en cono (`--laser-snr 75 --beam-angle 90`).
- **Posición del haz:** *sin haz*; *cerca*, punta en (3070, 2155), 45 px por debajo del satélite; *dentro*, punta en
  (3060, 1960), con el satélite en el eje del cono 150 px más abajo.
- **Se evalúan** los fotogramas 20 a 29 de cada serie: 30 por casilla. Acierto: confirmado con error de 3 px como
  máximo. **F** = fotogramas con un falso positivo (confirma algo a más de 10 px del satélite, o sin haber satélite).
- **Métodos:** *actual* (el código tal cual); *resta 30* y *resta 10* (restar la media local con esa caja de radio);
  *resta 10 + 10* (además, mediana de 10 fotogramas en vez de 5).

Aciertos de 30:

| Haz | SNR | Actual | Resta 30 | Resta 10 | Resta 10 + 10 |
|---|---|---|---|---|---|
| sin haz | sin satélite | 0 | 0 | 0 | 0 |
| sin haz | 4 | 4 | 4 | 4 | 0 |
| sin haz | 6 | 21 | 25 | 21 | 12 |
| sin haz | 8 | 30 | 30 | 30 | 23 |
| sin haz | 10 y 15 | 30 | 30 | 30 | 30 |
| cerca | sin satélite | 0 | 0 | 0 · **27 F** | 0 · **13 F** |
| cerca | 4 | 0 | 0 | 0 · **27 F** | 0 · **13 F** |
| cerca | 6 | 0 | 9 | 14 · **10 F** | 0 · **16 F** |
| cerca | 8 | 0 | 29 | 30 | 26 |
| cerca | 10 | 0 | 30 | 30 | 30 |
| cerca | 15 | 24 | 30 | 30 | 30 |
| dentro | sin satélite | 0 | 0 · **5 F** | 0 · **24 F** | 0 · **19 F** |
| dentro | 4 a 10 | 0 | 0 · **5 F** | 0 · **24 F** | 0 · **19-20 F** |
| dentro | 15 | 0 | 0 · **5 F** | 30 | 18 |

Con mediana de 20 fotogramas no hubo **ningún acierto** en ningún caso.

**Conclusiones:**

- **Resta 30** es la mejor opción: con el haz cerca pasa de 0 a 29-30 aciertos con SNR 8-10, sin falsos. Con el
  satélite dentro del haz no lo detecta y además da algún falso positivo.
- **Resta 10** no vale: confirma la punta del cono como si fuera el satélite.
- **Más fotogramas empeora:** el satélite se mueve y la mediana lo emborrona (error de unos 2 px con 10, nada con 20).
  No se ha probado con un satélite completamente quieto.

**Fotos reales** (apartado 5): con *resta 30* se confirman las mismas series que con el código actual. Con *resta 10*
aparecen o cambian detecciones en BEACONC, LAGEOS2 19:43:17 y TERRASARX, algo por debajo del centro; probablemente
son la punta del haz.

**Fallo encontrado en el código actual:** con el haz lejos de la columna central (punta en (3700, 2155)) no se detecta
nada, ni con SNR 15. El cálculo del movimiento de las estrellas toma trozos del haz por estrellas, da saltos, y el
detector cree que la montura maniobra (estado `inestable`).

Estas pruebas se hicieron con scripts temporales que no están en el repositorio. En este apartado el haz está en todos
los fotogramas, así que las cifras no son directamente comparables con las del apartado 4.

## Lo que no se ha probado

- La cámara receptora 585MC (17 series en `CopiaParcialDisco/Rx`).
- Series reales largas: la copia local solo tiene 5 fotogramas de cada una.
- Precisión sobre fotos reales: no hay posiciones de referencia.
- Satélite superpuesto a una estrella.

## 8. Batería sintética ampliada (26/12)

468 series de 30 fotogramas (18 puntuados por serie). Las imágenes, el Excel y la descripción de cómo se generaron
no están en el repositorio. Cómo repetirlo: [2026-12-26_deteccion_satelite.md](2026-12-26_deteccion_satelite.md).

SNR mínimo probado con el que cada algoritmo detecta al menos el 95 % de los fotogramas:

| Cámara y algoritmo | Sin haz | Haz lejos | Haz cerca | Dentro del haz | Falsos positivos |
|---|---|---|---|---|---|
| RASA `actual` | 8 | nunca | 20 | nunca | ninguno |
| RASA `resta` | 8 | nunca | 10 | nunca | pocos (solo dentro del haz) |
| RASA `dog` | 10 | nunca | 10 | 15 | muchos cerca y dentro |
| RASA `hessiano` | 10 | nunca | 6 | 8 | muchos sin satélite |
| RASA `combinado` | 8 | 8 | 20 | 8 | muchos con el haz cerca |
| 585MC colores | 0,5 | 0,5 | 0,5 | 2 | ninguno |
| 585MC luminancia | 0,5 | 0,5 | 0,5 | nunca | crecen dentro del haz |

`resta`, `dog`, `hessiano`, `combinado` y el detector de la 585MC son prototipos que no están en este documento como
código del detector `satelite_estatico.py`. Las sintéticas de la 585MC favorecen a la separación por colores (sin
estrellas y con colores ideales).

**Aviso (26/12): las cifras de la RASA de esta tabla tienen un sesgo.** El satélite estaba en el centro de
búsqueda y, entre varios candidatos, el programa elige el más cercano al centro. En una segunda prueba con el satélite
sorteado hasta 150 px del centro (60 series, solo 3 por celda, con el arreglo del haz lejos de `pruebas/`),
`hessiano` no detectó ningún fotograma y dio un 59 % de falsas alarmas. Por tanto, sus resultados de la tabla no son
válidos; `combinado`, que lo usa dentro del haz, no se ha repetido. Los dos kernels nuevos de esa prueba:

| Algoritmo | Detección | Falsas alarmas |
|---|---|---|
| `actual` | 54 % | 2 % |
| `resta` | 54 % | 6 % |
| `dog` | 59 % | 18 % |
| `hessiano` | 0 % | 59 % |
| `adaptado` (gaussiana menos media local) | 65 % | 25 % |
| `orientado` (resta el haz a lo largo de su eje) | 70 % | 13 % |

`orientado` es el mejor con el haz cerca del satélite (91 % con SNR 8, donde `actual` no detecta), pero sin satélite da
un 52 % de falsas alarmas. Con el satélite dentro del haz ninguno es fiable.

**Umbral dentro del haz para `orientado`.** Se exigió a las manchas de dentro del haz una SNR mínima mayor que la
general (5). Con 80 series nuevas (otras semillas, 4 por celda):

| SNR mínima dentro del haz | Detección | Falsas alarmas |
|---|---|---|
| 5 (sin cambio) | 65 % | 16 % |
| 7 | 71 % | 0,1 % |
| 9 | 66 % | 0 % |
| 12 | 65 % | 0 % |

Con 7, haz cerca: 92 % de detección desde SNR 8. Satélite dentro del haz: solo se detecta con SNR 15 (92 %). El valor se
eligió sobre estas mismas series y no se ha probado en fotos reales.

## 9. Fotos y vídeos reales completos: revisión visual (26/12)

86 series (17.443 fotogramas) de las dos cámaras. No hay posición verdadera: lo que sigue es la revisión a ojo de
Francisco Ramón Sáez sobre las imágenes con las detecciones marcadas.

- **STARLETTE:** el satélite es tan tenue que la mayoría de las veces tampoco se localiza a ojo. El algoritmo lo marca
  a veces como candidato y alguna vez lo confirma. Se considera al borde del límite de detección.
- **TANDEMX:** lo marca bien, pero en el campo aparece un segundo objeto blanco brillante. Probablemente sea
  TerraSAR-X, que vuela en formación con él (sin comprobar).
- **PAZ:** el único caso sin detección es cuando el satélite sale como una línea, supuestamente porque se movió la
  cámara. No medir ahí es lo correcto.
- **585MC, colores frente a luminancia:** dan casi lo mismo en todas las series reales. La mejora de separar por colores
  solo se ha visto en sintéticas.
- **RASA:** ningún algoritmo resulta fiable: o no ven el satélite o marcan cosas que no lo son. La posición (3065, 2008)
  se confirma inmóvil en ETALON2 y en PAZ; probablemente es un defecto del sensor que no está en el mapa de píxeles
  calientes.
