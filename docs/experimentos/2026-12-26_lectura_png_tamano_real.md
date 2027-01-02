# Coste de leer un fotograma PNG a tamaño real

- **Fecha:** 2026-12-26 · **Autor:** Juan (equipo de imagen y apuntado) · **Issue:** 23
- **Pregunta:** ¿Cuánto cuesta leer y decodificar un PNG RAW8 a tamaño completo de cada cámara (ASI585MC 3840×2160 y ASI2600MM 6248×4176), y cabe en el periodo de la cámara (240 y 285 ms) y en el presupuesto de ~100 ms por fotograma?
- **Resultado esperado:** ≈ 110 ms (SFEL) y ≈ 340 ms (RASA), la extrapolación lineal del registro del 24/12 (`2026-12-24_sesion_y_tiempo_por_fotograma.md`, SUPUESTO) a partir de recortes de 512×512.

## Técnica

Banco de medida `prototypes/bench/BM_LecturaPng.cpp` (opción de CMake `DEGORAS_BUILD_BENCH`, desactivada por defecto; no entra en ctest). Sobre los mismos ficheros y con la caché del sistema de ficheros ya caliente (una pasada de calentamiento que no se cuenta), mide por separado:

1. leer el fichero entero a memoria (`std::ifstream`);
2. decodificar el PNG desde memoria a 8 bits (stb_image, la librería que usa `dpot`);
3. pasar de 8 a 16 bits (×257) y guardar en un vector (lo que `loadFrame` deja en `Frame::image`);
4. `dpot::io::loadFrame` completo (abrir, decodificar y convertir);
5. `PngSequenceSource::read` completo (comprobación de la cabecera, `loadFrame`, `.txt`, hora y `Frame`);
6. (alternativa) leer el fichero **sin comprimir** (RAW8 plano, escrito antes por el propio banco) y pasarlo a 16 bits;
7. (alternativa) `loadFrame` con K hilos a la vez, cada uno con un fotograma distinto: tiempo total / fotogramas (rendimiento, no latencia).

Las fases 1–3 reproducen por separado lo que hace la 4; 4 y 5 incluyen a 1–3, y 5 − 4 es lo que añade la fuente. Se usa `steady_clock`. No se modifica ningún código de `libs/`: para separar la decodificación se enlaza el target `stb` que `dpot` ya construye.

## Parámetros

| Parámetro | Valor |
| --- | --- |
| Tipo de compilación | Release (`-O3 -DNDEBUG`) |
| Toolchain | ucrt64 y clang64 |
| Pasadas por medida | 2 (series reales, 100 lecturas por fase) y 3 (series sintéticas, 180 lecturas); una pasada de calentamiento aparte |
| Lecturas por fase | ≥ 50 por serie en cada pasada (series de 50 y 60 fotogramas) |
| Hilos | 1 en las fases 1–6; 2, 4 y 8 (sintéticas) o 2 y 4 (reales) en la 7 |
| CPU | 13th Gen Intel Core i7-13620H (6 núcleos de rendimiento y 4 de eficiencia, 16 hilos), portátil, Windows 11 |
| Disco | Caché del sistema de ficheros caliente; el disco frío **no** se mide |
| `frame_period` de `PngSequenceSource` | 285 ms (solo para que abra; no se espera) |

## Datos usados

**Series reales** (las dos cámaras, noche del 28/10/2026, RAW8; entregadas para este experimento, **no están en el repositorio**; ruta local `…/Fotitos/<carpeta de sesión>/AAAA-MM-DD-HHMM_d-CapObj_NNNN.PNG` con su `.PNG.txt`). 50 fotogramas por serie:

| Serie (carpeta de sesión) | Cámara | Tamaño | Exposición / ganancia | PNG medio |
| --- | --- | --- | --- | --- |
| `2026-10-28_18_28_09Z` | ASI585MC Pro, `Raw Format = ON` | 3840×2160 | 300 ms / 531 | 8,3 MB |
| `2026-10-28_19_42_56Z` | ASI585MC Pro, `Raw Format = ON` | 3840×2160 | 400 ms / 557 | 8,3 MB |
| `2026-10-28_18_28_15Z` | ASI2600MM Pro | 6248×4176 | 100 ms / 483 | 26,1 MB |
| `2026-10-28_19_42_57Z` | ASI2600MM Pro | 6248×4176 | 100 ms / 475 | 26,1 MB |

(Exposición y ganancia, las del primer fotograma de cada serie.) La carpeta `images/` de la raíz (la de los tests `IT_*` de `dpot`) no existe en esta copia del repositorio, por lo que se usan las series entregadas aparte.

**Series sintéticas** (secundarias, de una primera medida): 60 fotogramas por cámara a tamaño completo con `prototypes/python/generar_sinteticas.py --camera 585MC|RASA --num-frames 60 --laser-beam --saturate`, semillas 2301 (SFEL) y 2302 (RASA), con Python 3.12, numpy 2.5.5 y Pillow 13.0.0 (las versiones de `requirements.txt`). PNG de 5,8 y 15,8 MB (≈ 0,6 B/px). **La compresión de una imagen sintética no es la de una real**: el PNG sintético lo escribe Pillow (compresión por defecto) y el real lo escribe ASICap.

## Métrica

Milisegundos por fotograma: media, mediana, percentil 95 (rango más próximo, ⌈0,95·n⌉) y máximo, por fase. Se compara con el periodo de cada cámara (240 y 285 ms, plan issue 23) y con la extrapolación del 24/12.

## Resultado

### Series reales, media por fase (ms por fotograma, 100 lecturas por celda)

| Fase | SFEL 18_28_09 ucrt64 | SFEL 18_28_09 clang64 | SFEL 19_42_56 ucrt64 | SFEL 19_42_56 clang64 | RASA 18_28_15 ucrt64 | RASA 18_28_15 clang64 | RASA 19_42_57 ucrt64 | RASA 19_42_57 clang64 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1. leer el fichero | 2,79 | 4,19 | 2,14 | 4,04 | 11,30 | 12,13 | 11,82 | 12,47 |
| 2. decodificar (8 bits) | 30,64 | 38,71 | 17,32 | 37,57 | 203,20 | 213,70 | 215,01 | 217,93 |
| 3. pasar a 16 bits | 1,80 | 2,37 | 1,53 | 2,31 | 7,08 | 7,30 | 7,31 | 7,45 |
| 4. `loadFrame` | 70,10 | 68,07 | 37,77 | 68,39 | 311,07 | 307,99 | 308,49 | 313,99 |
| 5. `PngSequenceSource::read` | 80,35 | 68,89 | 57,58 | 69,28 | 311,17 | 308,78 | 310,63 | 315,34 |
| 6. sin comprimir (leer + 16 bits) | 10,46 | 5,67 | 7,57 | 5,76 | 32,24 | 19,06 | 33,03 | 19,52 |
| 7. `loadFrame`, 2 hilos | 41,73 | 42,38 | 47,62 | 42,50 | 182,21 | 180,68 | 178,89 | 158,47 |
| 7. `loadFrame`, 4 hilos | 26,29 | 23,79 | 28,40 | 23,43 | 88,62 | 101,35 | 102,37 | 51,13 |

### Series reales, `PngSequenceSource::read` completo (la medida que importa para el simulador)

| Serie | Toolchain | Media | Mediana | p95 | Máximo |
| --- | --- | ---: | ---: | ---: | ---: |
| SFEL 18_28_09 | ucrt64 | 80,35 | 77,60 | 94,75 | 106,89 |
| SFEL 18_28_09 | clang64 | 68,89 | 69,07 | 74,96 | 78,02 |
| SFEL 19_42_56 | ucrt64 | 57,58 | 46,06 | 103,34 | 181,20 |
| SFEL 19_42_56 | clang64 | 69,28 | 69,33 | 72,97 | 76,42 |
| RASA 18_28_15 | ucrt64 | 311,17 | 312,49 | 331,38 | 345,27 |
| RASA 18_28_15 | clang64 | 308,78 | 308,10 | 319,91 | 349,62 |
| RASA 19_42_57 | ucrt64 | 310,63 | 310,56 | 325,93 | 353,81 |
| RASA 19_42_57 | clang64 | 315,34 | 313,86 | 326,83 | 353,76 |

### Series sintéticas (secundarias), media por fase (180 lecturas por celda)

| Fase | SFEL ucrt64 | SFEL clang64 | RASA ucrt64 (típica / atípica) | RASA clang64 |
| --- | ---: | ---: | ---: | ---: |
| 1. leer el fichero | 2,99 | 3,03 | 7,55 / 4,77 | 7,66 |
| 2. decodificar (8 bits) | 142,84 | 140,81 | 429,22 / 244,62 | 412,71 |
| 3. pasar a 16 bits | 2,36 | 2,32 | 7,34 / 4,68 | 7,32 |
| 4. `loadFrame` | 161,66 | 159,06 | 491,84 / 278,13 | 473,47 |
| 5. `PngSequenceSource::read` | 163,92 | 159,81 | 465,57 / 281,08 | 476,58 |

La RASA sintética en ucrt64 se midió cuatro veces: 431, 245, 429 y una cuarta con mediana de 277 ms y p95 de 503 ms (dos modos de funcionamiento en la misma ejecución). Las demás medidas (clang64, 2 ejecuciones; SFEL, 3) son estables.

## Comparación con lo esperado

| Cámara | Esperado (24/12) | Medido (`PngSequenceSource::read`, media, series reales) | Periodo |
| --- | --- | --- | --- |
| ASI585MC | ≈ 110 ms | 58–80 ms (ucrt64), 69 ms (clang64) | 240 ms |
| ASI2600MM | ≈ 340 ms | 311 ms (ucrt64), 309–315 ms (clang64) | 285 ms |

- **RASA: coincide** (un 9 % por debajo de lo previsto), y la conclusión del 24/12 se confirma: **leer el PNG de la RASA tarda ≈ 1,1 veces el periodo** (285 ms), así que sin lectura anticipada en varios hilos no se puede mantener la cadencia, y el procesado se suma encima.
- **SFEL: no coincide, es más rápido** (70 ms frente a 110): ≈ 30 % del periodo. Hipótesis (no comprobada): la extrapolación partía de recortes sintéticos de 512×512 que Pillow había comprimido, y el PNG real de ASICap casi no comprime (1 B/px), con lo que decodifica antes. La serie sintética a tamaño completo tarda **más** (160 ms SFEL, 430–490 ms RASA) que la real, por la misma razón.
- **Nada de esto es el coste de leer del disco**: la caché estaba caliente.

## Coste por fotograma

Lectura de un fotograma con `PngSequenceSource::read` (a tamaño completo, un hilo, series reales, ucrt64/clang64, CPU descrita arriba): **≈ 60–80 ms (SFEL)** y **≈ 310 ms (RASA)**. De ellos, abrir y leer el fichero son 2–4 ms (SFEL) y 11–12 ms (RASA), decodificar a 8 bits 17–39 ms y 203–218 ms, y pasar a 16 bits 2 ms y 7 ms. **`loadFrame` cuesta más que leer, decodificar a 8 bits y ensanchar con nuestro propio bucle** (fases 1 + 2 + 3 frente a 4, clang64: 45 frente a 68 ms en la SFEL y 233 frente a 308 ms en la RASA, es decir, ≈ 25 y ≈ 75 ms más); la causa no se ha investigado (lo más probable es la ruta de 16 bits de stb). `dpot` es una biblioteca del ROA sin modificar y no se ha tocado: queda anotado como posible mejora.

Con K hilos decodificando fotogramas distintos a la vez (fase 7, series reales): SFEL 42 ms con 2 hilos y 24 con 4; RASA 180 ms con 2 hilos y 90–100 ms con 4 (una medida atípica de 51 ms). Con las series sintéticas, 8 hilos ya no mejoraban a 4 (mezcla de núcleos de rendimiento y de eficiencia).

Memoria de un `Frame` (muestras de 16 bits): 16,6 MB (SFEL) y 52,2 MB (RASA); 60 fotogramas en memoria son 1,0 GB y 3,1 GB.

## Decisión

**[Decidido, 26/12/2026]** (se desarrolla en `docs/diseno/simulador.md`, §4.3 y §11):

- **No basta la lectura síncrona**: en la RASA la lectura sola supera el periodo y en la SFEL consume un tercio del periodo y buena parte de los ~100 ms de presupuesto.
- **Con una sola lectura anticipada tampoco basta para la RASA** (el ritmo lo marca la lectura, ≈ 310 ms > 285 ms). Hace falta decodificar **al menos dos fotogramas a la vez** (≈ 180 ms de rendimiento, el 63 % del periodo) y mejor cuatro (≈ 90–100 ms).
- Precarga en memoria o formato sin comprimir (6–33 ms por fotograma) quedan como alternativas; la segunda obliga a mantener otro formato.
- **Lectura anticipada como decorador `ReadAheadSource` con K réplicas y buffer de reordenación**, no dentro de `PngSequenceSource`, porque un solo hilo no llega en la RASA (≈ 310 ms > 285 ms).
- **K automático:** al abrir, se mide la decodificación de unos pocos fotogramas y K = ⌈tiempo / periodo⌉ + 1, con un máximo configurable; `--read-ahead` lo fuerza. Con estas medidas, K = 2 (SFEL) y K = 3 (RASA). Cabe en el arranque de 4–5 s.
- **Hora de los fotogramas:** la original de la serie; no se añade `TimeBasis::Simulated`.
- **Señal de montura:** fábrica desde memoria en `libs/mount_signal`, sin ficheros temporales.
- **Bucle de la serie** como opción `--loop`, desactivada por defecto.

## Limitaciones

- **Solo cuatro series de una sola noche** (28/10/2026), dos por cámara, con exposiciones de 100 a 400 ms y ganancias de 475 a 557. Otras condiciones (ganancia, ruido, cielo con Luna) cambian cuánto comprime el PNG y, por tanto, el coste.
- **Un solo ordenador, un portátil con CPU híbrida** (núcleos de rendimiento y de eficiencia, frecuencia variable). Hay ejecuciones atípicas: una de las cuatro de la RASA sintética en ucrt64 salió un 43 % más rápida (245 frente a 430 ms de decodificación), y en la SFEL real de ucrt64 las medianas y los p95 varían más que en clang64 (p. ej., máximo de 181 ms en una serie). No se fijó la afinidad de hilos ni se desactivó el ahorro de energía. **Los tiempos son órdenes de magnitud fiables, no cifras exactas.**
- **Caché del sistema de ficheros caliente:** el disco frío no se mide (la primera lectura de una serie será más lenta); la medida del formato sin comprimir (fase 6) depende además de si el fichero recién escrito estaba en caché (6–10 ms frente a 6 ms en dos ejecuciones iguales de la SFEL).
- La medida va por **un solo hilo de lectura** (fases 1–6); la fase 7 solo mide `loadFrame` y no incluye comprobación de cabecera, `.txt` ni hora, que añaden ≈ 1–2 ms.
- No mide el **procesado** (detección, centroide) ni el procesado concurrente con la lectura: eso lo medirá la implementación de la lectura anticipada (issue 23, parte siguiente).
- **`dpot::io::loadFrame` es entre 25 y 75 ms más lento que nuestro bucle de conversión** (leer, decodificar a 8 bits y ensanchar: 45 frente a 68 ms en la SFEL y 233 frente a 308 ms en la RASA, clang64). No se modifica `dpot` (biblioteca del ROA; la fuente la usa por la decisión D12 de `fuente_fotogramas.md`, y `calibracion.md` D12 fija no modificar `dpot`), así que el simulador paga ese coste y K lo incluye.
- Las series sintéticas se generaron con Pillow y numpy en versiones de `requirements.txt`, pero con un intérprete distinto del que fija el proyecto (Python 3.12 de Windows); no se ha comprobado que den los mismos bytes en otro intérprete.

## Pendiente

- **Confirmar las cifras en el equipo de la estación** (otra CPU, sin núcleos de eficiencia ni ahorro de energía variable) y con más sesiones, exposiciones y ganancias, antes de fijar los valores por defecto del máximo de K y del número de fotogramas de la medida inicial.
- Medir el procesado concurrente con la lectura anticipada cuando exista `ReadAheadSource`.

## Cómo repetirlo

```
cmake -S . -B <build> -DCMAKE_BUILD_TYPE=Release -DDEGORAS_BUILD_BENCH=ON
cmake --build <build> --target BM_LecturaPng
<build>/prototypes/bench/BM_LecturaPng <carpeta_serie> --pasadas 2 --crudo <carpeta_temporal> --hilos 2,4
```

La carpeta de la serie contiene los `AAAA-MM-DD-HHMM_d-CapObj_NNNN.PNG` y sus `.txt`. Para una serie sintética: `python prototypes/python/generar_sinteticas.py --camera 585MC --num-frames 60 --laser-beam --saturate --seed 2301 --out-dir <carpeta>`. `--crudo` escribe en esa carpeta una copia sin comprimir de la serie (se puede borrar después).
