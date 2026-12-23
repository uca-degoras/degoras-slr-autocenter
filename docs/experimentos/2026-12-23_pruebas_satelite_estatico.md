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
$G = "prototypes/python/generador_sinteticas/generar_sinteticas_new.py"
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

Sin falsos positivos y con un error similar (0,8–1,0 px). Falta probarlo con el satélite dentro del haz, con las fotos
reales y con las pruebas automáticas.

## Lo que no se ha probado

- La cámara receptora 585MC (17 series en `CopiaParcialDisco/Rx`).
- Series reales largas: la copia local solo tiene 5 fotogramas de cada una.
- Precisión sobre fotos reales: no hay posiciones de referencia.
- Satélite dentro del haz o superpuesto a una estrella.
