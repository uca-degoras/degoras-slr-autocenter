# Lectura anticipada del simulador con K automático

- **Fecha:** 2026-12-26 · **Autor:** Juan (equipo de imagen y apuntado) · **Issue:** 23
- **Pregunta:** Con `ReadAheadSource` y K automático, ¿el simulador entrega los fotogramas reales de las dos cámaras al ritmo de su periodo (240 ms la SFEL, 285 ms la RASA) y sin descartar ninguno en `Realtime`? ¿Qué K elige y cuánto cuesta arrancar y dar la vuelta con `--loop`?
- **Resultado esperado:** Con la lectura sin anticipar, el registro `2026-12-26_lectura_png_tamano_real.md` midió ≈ 58–80 ms (SFEL) y ≈ 310 ms (RASA) por fotograma frente a periodos de 240 y 285 ms: la RASA no cabía en un solo hilo. Con K = ceil(t / periodo) + 1 se espera cumplir el periodo en las dos (≈ K = 2 en la SFEL y 3–4 en la RASA con aquellas cifras), con tiempo entre entregas igual al periodo y cero descartados.

## Técnica

`ReadAheadSource` (`libs/simulator`): K réplicas de la fuente PNG, cada una con su fichero abierto; la réplica j salta con `skip_to` a los índices i ≡ j (mod K), los decodifica y los deja en un buffer de reordenación acotado a K + 2 fotogramas, que entrega en orden de índice. K automático (decisión del 26/12/2026): al abrir se leen 3 fotogramas de una réplica de prueba, se descarta el primero (calienta la caché de ficheros), se toma la mediana de los otros dos y K = ceil(mediana / periodo) + 1 con tope 4 (configurable). `open()` espera a tener K fotogramas decodificados antes de devolver, para que `PacedSource` ancle su reloj con la serie ya en marcha.

Banco `prototypes/bench/BM_ReadAhead.cpp` (opción `DEGORAS_BUILD_BENCH`, fuera de ctest). Usa la cadena completa de `make_simulator` (`PngSequenceSource` → [`LoopSource`] → `ReadAheadSource` → `IncidentSource` → `PacedSource`, sin incidencias; el bucle y la fuente PNG van dentro de cada réplica) y recorre la serie con un consumidor sin trabajo: pide el siguiente fotograma en cuanto recibe el anterior. Dos recorridos por serie:

- **Realtime:** por cada fotograma se anota el tiempo desde la entrega anterior y el retraso respecto a su instante de reproducción (llegada − (primera llegada + índice × periodo)); al final, los descartados por `PacedSource`.
- **Fast:** sin esperas, tiempo medio por fotograma (rendimiento puro de la lectura anticipada).

Además, con `--vueltas 3` (activa `--loop`) se mide el paso por el principio de cada vuelta, y con `--carga N` se ejecutan N hilos ocupados (cálculo sobre un búfer de 16 MB por hilo) que imitan al procesado mientras se reproduce: arrancan con el primer fotograma entregado, como el procesado (y el K automático se mide antes, sin carga), o, con `--carga-antes 1`, antes de abrir, y entonces el K automático se mide con la máquina ya cargada. **No hay detector real en el repositorio** (solo detectores de prueba), así que es una carga sintética y no la de un detector concreto.

## Parámetros

| Parámetro | Valor |
| --- | --- |
| Tipo de compilación | Release (`-O3 -DNDEBUG`) |
| Toolchain | ucrt64 y clang64 |
| K | Automático (`workers = 0`), tope 4, `depth` = 2, 3 fotogramas de prueba |
| Fotogramas por recorrido | 50 (una serie completa); 150 con `--vueltas 3` |
| Periodo | 240 ms (ASI585MC), 285 ms (ASI2600MM) |
| CPU | 13th Gen Intel Core i7-13620H (6 núcleos de rendimiento y 4 de eficiencia, 16 hilos), portátil, Windows 11 |
| Disco | Caché del sistema de ficheros caliente (tras el calentamiento del propio K automático); el disco frío **no** se mide |
| Consumidor | Sin trabajo por fotograma (no incluye detección ni procesado), salvo en la sección «Con carga» |
| Carga en paralelo | 8 hilos ocupados (la mitad de los 16 hilos lógicos; la CPU tiene 10 núcleos físicos) |
| Alimentación y energía | Corriente alterna conectada (batería al 77 %), plan de energía «Turbo» de Windows (ASUS TUF Gaming F17 FX707VV, 32 GB de RAM) |

## Datos usados

Las cuatro series reales de la noche del 28/10/2026 de la parte 1 (RAW8, 50 fotogramas cada una; **no están en el repositorio**): `2026-10-28_18_28_09Z` y `2026-10-28_19_42_56Z` (ASI585MC, 3840×2160, 240 ms) y `2026-10-28_18_28_15Z` y `2026-10-28_19_42_57Z` (ASI2600MM, 6248×4176, 285 ms).

## Métrica

Tiempo entre entregas consecutivas (media, p95, máximo) frente al periodo; retraso sobre el instante de reproducción (media, p95, máximo); fotogramas descartados (`SourceStats::dropped`); K elegido y mediana de decodificación medida; duración de `open()`.

## Resultado

**Realtime, K automático, 50 fotogramas:**

| Serie | Toolchain | K (decodificación medida) | `open()` | Entre entregas, media / p95 / máx (ms) | Retraso máx (ms) | Descartados |
| --- | --- | --- | --- | --- | --- | --- |
| ASI585MC `18_28_09Z` | ucrt64 | 2 (31,7 ms) | 164 ms | 240,0 / 240,0 / 240,0 | 0,0 | 0 |
| ASI585MC `19_42_56Z` | ucrt64 | 2 (33,3 ms) | 174 ms | 240,0 / 240,1 / 240,2 | 0,2 | 0 |
| ASI585MC `18_28_09Z` | clang64 | 2 (36,8 ms) | 176 ms | 240,0 / 240,0 / 240,3 | 0,3 | 0 |
| ASI585MC `19_42_56Z` | clang64 | 2 (32,2 ms) | 160 ms | 240,0 / 240,0 / 240,2 | 0,2 | 0 |
| ASI2600MM `18_28_15Z` | ucrt64 | 2 (142,3 ms) | 620 ms | 285,0 / 285,0 / 285,1 | 0,1 | 0 |
| ASI2600MM `19_42_57Z` | ucrt64 | 2 (152,6 ms) | 668 ms | 285,0 / 285,1 / 285,2 | 0,2 | 0 |
| ASI2600MM `18_28_15Z` | clang64 | 2 (144,0 ms) | 607 ms | 285,0 / 285,0 / 285,0 | 0,0 | 0 |
| ASI2600MM `19_42_57Z` | clang64 | 2 (145,2 ms) | 606 ms | 285,0 / 285,1 / 285,3 | 0,3 | 0 |

**Fast (sin esperas), rendimiento de la lectura anticipada con el mismo K:**

| Cámara | ucrt64 (ms/fotograma) | clang64 (ms/fotograma) |
| --- | --- | --- |
| ASI585MC (K = 2) | 16,6 y 17,5 | 17,0 y 16,8 |
| ASI2600MM (K = 2) | 74,7 y 74,1 | 73,2 y 73,4 |

**Con `--loop` (3 vueltas, 151 fotogramas, una serie por cámara, Realtime):**

| Cámara | Cadena | Toolchain | Entre entregas media / p95 / máx (ms) | Retraso medio / máx (ms) | Descartados |
| --- | --- | --- | --- | --- | --- |
| ASI585MC | Primera versión (se reabría la cadena entera en cada vuelta) | ucrt64 | 240,5 / 241,4 / 306,3 | 4,3 / 67,7 | 0 |
| ASI2600MM | Primera versión | ucrt64 | 286,3 / 287,7 / 477,0 | 13,4 / 206,0 | 0 |
| ASI585MC | **Bucle debajo de la lectura anticipada** | ucrt64 | 240,0 / 240,0 / 240,2 | 0,0 / 0,2 | 0 |
| ASI585MC | **Bucle debajo de la lectura anticipada** | clang64 | 240,0 / 240,0 / 240,4 | 0,0 / 0,4 | 0 |
| ASI2600MM | **Bucle debajo de la lectura anticipada** | ucrt64 | 285,0 / 285,1 / 285,3 | 0,0 / 0,3 | 0 |
| ASI2600MM | **Bucle debajo de la lectura anticipada** | clang64 | 285,0 / 285,0 / 285,2 | 0,0 / 0,2 | 0 |

El salto al dar la vuelta desaparece: el primer fotograma de cada vuelta llega en su periodo (retraso máximo de 0,4 ms, el mismo que en cualquier otro fotograma). Rendimiento sin esperas con bucle (Fast, K = 2): SFEL 18,9 ms/fotograma (ucrt64 y clang64), RASA 79,8 ms (ucrt64) y 78,6 ms (clang64), a la par de la serie sin bucle (≈ 17 y ≈ 74 ms).

**Con carga en paralelo (8 hilos ocupados), serie `18_28_09Z` (SFEL) y `18_28_15Z` (RASA), K automático, 50 fotogramas:**

| Cámara | Toolchain | Carga | K (decodificación medida) | Entre entregas media / p95 / máx (ms), Realtime | Retraso máx (ms) | Descartados | Fast, ms/fotograma |
| --- | --- | --- | --- | --- | --- | --- | --- |
| ASI585MC | ucrt64 | ninguna | 2 (33,2 ms) | 240,0 / 240,0 / 240,1 | 0,1 | 0 | 17,6 |
| ASI585MC | ucrt64 | desde el primer fotograma entregado | 2 (31,6 ms) | 240,0 / 240,0 / 240,1 | 0,1 | 0 | 26,7 |
| ASI585MC | ucrt64 | antes de abrir | 2 (52,2 ms) | 240,0 / 240,0 / 240,1 | 0,1 | 0 | 27,1 |
| ASI585MC | clang64 | desde el primer fotograma entregado | 2 (32,3 ms) | 240,0 / 240,0 / 240,0 | 0,0 | 0 | 26,6 |
| ASI585MC | clang64 | antes de abrir | 2 (50,5 ms) | 240,0 / 240,0 / 240,0 | 0,0 | 0 | 27,3 |
| ASI2600MM | ucrt64 | ninguna | 2 (143,4 ms) | 285,0 / 285,1 / 285,2 | 0,2 | 0 | 74,1 |
| ASI2600MM | ucrt64 | desde el primer fotograma entregado | 2 (141,0 ms) | 285,0 / 285,0 / 285,1 | 0,1 | 0 | 103,8 |
| ASI2600MM | ucrt64 | antes de abrir | 2 (194,5 ms) | 285,0 / 285,1 / 285,1 | 0,1 | 0 | 102,2 |
| ASI2600MM | clang64 | desde el primer fotograma entregado | 2 (136,8 ms) | 285,0 / 285,0 / 285,0 | 0,1 | 0 | 98,7 |
| ASI2600MM | clang64 | antes de abrir | 2 (192,3 ms) | 285,0 / 285,0 / 285,0 | 0,0 | 0 | 100,9 |

Con la máquina cargada la decodificación se encarece (de ≈ 33 a ≈ 52 ms en la SFEL y de ≈ 145 a ≈ 195 ms en la RASA cuando el K automático se mide ya con carga), y el rendimiento sin esperas empeora ≈ 45 % (RASA: de ≈ 74 a ≈ 105 ms por fotograma), pero con K = 2 sigue holgadamente por debajo del periodo y no se descarta ningún fotograma en Realtime. El K automático no cambia con la carga (2 en todos los casos): ⌈195 / 285⌉ + 1 = 2.

**Diferencia con la parte 1 (misma sesión, mismo build ucrt64 Release, serie RASA `18_28_15Z`, caché de ficheros caliente, corriente alterna, plan «Turbo»):**

| Fase | Parte 1 (clang64, otra sesión) | Esta sesión, `BM_LecturaPng` ronda 1 / ronda 2 (ucrt64) | Esta sesión, `BM_ReadAhead` (K automático, sonda de decodificación) |
| --- | ---: | ---: | ---: |
| 1. leer el fichero | 12,13 ms | 6,38 / 6,25 ms | — |
| 2. decodificar a 8 bits | 213,70 ms | 100,49 / 99,50 ms | — |
| 3. pasar a 16 bits | 7,30 ms | 4,22 / 4,13 ms | — |
| Suma de las fases 1 + 2 + 3 | ≈ 233 ms | 111,1 / 109,9 ms | — |
| 4. `loadFrame` | 307,99 ms | 144,87 / 145,65 ms | — |
| 5. `PngSequenceSource::read` | 308,78 ms | 145,82 / 145,83 ms | 148,0 / 151,6 ms (mediana de 2 lecturas de la sonda) |

(Los ≈ 233 ms de la parte 1 son la **suma de las fases 1 a 3**, no `loadFrame`; los ≈ 145 ms de esta sesión son `loadFrame` y `PngSequenceSource::read`. En igualdad de fase, la parte 1 midió 308 ms y esta sesión 145 ms.)

## Comparación con lo esperado

- **Cadencia:** coincide. En las dos cámaras y las dos toolchains el tiempo entre entregas es el periodo (variación máxima de 0,4 ms), sin descartar fotogramas, también con `--loop` y con carga en paralelo.
- **K:** no coincide con la previsión de K = 3–4 para la RASA. La decodificación medida al abrir fue de ≈ 140–155 ms (RASA) y ≈ 32–37 ms (SFEL), por lo que K = 2 en las dos cámaras. **K = 2 aguanta mientras la decodificación no pase de 2 periodos**: con K réplicas el rendimiento es decodificación / K, que cabe en un periodo si decodificación ≤ K × periodo (570 ms en la RASA, 480 ms en la SFEL); **el +1 de la fórmula es margen** (para el procesado que compite por los núcleos y para la variabilidad). Con la decodificación de hoy, la RASA cabría incluso con K = 1 (≈ 145 ms < 285 ms): el margen de K = 2 es el que absorbe la carga de arriba.
- **Diferencia de decodificación con la parte 1 (≈ 2,1 veces):** en la misma sesión y con el mismo binario, `BM_LecturaPng` y `BM_ReadAhead` coinciden (145 frente a 148–152 ms): **no hay diferencia entre bancos ni entre la sonda del K automático y la lectura completa**, así que la sonda no es un error. La diferencia es entre sesiones, y es **uniforme**: todas las fases de la parte 1 son 1,9–2,1 veces las de hoy (lectura 12,1 frente a 6,3; decodificación 213,7 frente a 100; 16 bits 7,3 frente a 4,2; `loadFrame` 308 frente a 145), y la relación `loadFrame` / (fases 1 + 2 + 3) es la misma (1,32 en la parte 1; 1,31 hoy). Un cambio de código, de caché de ficheros (calientes en ambas) o de E/S no escala todas las fases por igual; sí lo hace una CPU que va a otra velocidad. Hoy: i7-13620H (10 núcleos, 16 hilos, 6 de rendimiento y 4 de eficiencia), reloj nominal de 2,4 GHz, corriente alterna y plan «Turbo». **La parte 1 no anotó el plan de energía ni si iba con batería**, así que la causa concreta (límite de potencia o de temperatura, plan de ahorro, otro proceso en segundo plano) **no se puede confirmar**. Se probó la hipótesis «aquella sesión corrió en núcleos de eficiencia» fijando `BM_LecturaPng` a los 4 núcleos de eficiencia (afinidad `F000`): da `loadFrame` 174,5 ms (lectura 12,2; decodificación 87,8; 16 bits 7,1) frente a 144,1 ms con los de rendimiento (`0FFF`); reproduce los 12 y 7 ms de lectura y de conversión de la parte 1, pero **no** sus 308 ms de `loadFrame` ni sus 214 ms de decodificación, así que esa hipótesis sola **no basta**. Conclusión: variabilidad entre sesiones de esta máquina de un factor ≈ 2 sin causa identificada; el K automático la absorbe (mide en cada ejecución), pero las cifras absolutas hay que repetirlas en el equipo del ROA.
- **Arranque:** `open()` cuesta una decodificación por réplica en paralelo más la prueba (≈ 150–190 ms en la SFEL, ≈ 590–650 ms en la RASA; hasta ≈ 270 y ≈ 900 ms con carga antes de abrir), dentro de los 4–5 s de arranque aceptables.

## Coste por fotograma

Sin esperas, con K = 2: ≈ 17 ms (SFEL) y ≈ 74 ms (RASA) por fotograma entregado, en las dos toolchains (sin diferencias apreciables entre ucrt64 y clang64); con 8 hilos ocupados en paralelo, ≈ 27 ms y ≈ 100–107 ms. Es el ritmo máximo al que la lectura anticipada puede entregar, no el coste que paga el consumidor: las réplicas trabajan en paralelo con el procesado y, en Realtime, el fotograma llega siempre antes de su instante (espera residual 0 ms). Sin carga, ambas cifras caben en el presupuesto de ~100 ms por fotograma; con 8 hilos ocupados, la RASA lo roza (≈ 100–107 ms), pero sigue siendo un tercio del periodo y, como se entrega en paralelo con el procesado, no descarta nada.

## Decisión

**Pendiente de revisión.** La lectura anticipada con K automático cumple el periodo de las dos cámaras en estas series, con y sin carga en paralelo, y se propone como fuente por omisión del simulador. El salto al dar la vuelta con `--loop` queda resuelto con el bucle debajo de la lectura anticipada (cadena decidida el 26/12/2026). K = 2 aguanta mientras la decodificación no pase de 2 periodos; el +1 de la fórmula es margen.

## Limitaciones

- **Una sola máquina** (portátil, CPU híbrida) y **variabilidad no explicada** entre ejecuciones (ver arriba): las cifras de esta tabla y las de la parte 1 difieren en un factor ≈ 2 sin cambio de código. Los mismos números en el equipo del ROA pueden dar otro K.
- **Carga sintética:** los 8 hilos ocupados no son un detector: no hay detector real en el repositorio. Se mide con un cálculo en bucle sobre 16 MB por hilo; un detector real (acceso a la imagen del propio fotograma, hilos propios) puede competir de otra forma por la memoria y los núcleos. Hay que repetirlo cuando existan los detectores (issues 19 y 20).
- **Caché de ficheros caliente:** el disco frío no se mide (los PNG pesan ≈ 1 byte/píxel, y la primera lectura de una serie grande en disco lento puede ser mayor que el periodo).
- **Vuelta con `--loop`:** la fuente PNG de cada réplica solo salta hacia delante, así que al cruzar de vuelta cada réplica la cierra y la abre de nuevo (escanear la carpeta y validar cabeceras; no decodifica). Ese coste queda oculto por la lectura anticipada en estas medidas (retraso máximo de 0,4 ms); con una carpeta en un disco lento o en red podría no ocultarse. La cadena de arriba no se reabre.
- **Memoria:** hasta K + 2 fotogramas decodificados (16 bits por píxel: ≈ 17 MB cada uno en la SFEL y ≈ 52 MB en la RASA, de ahí ≈ 66 MB y ≈ 209 MB con K = 2 y `depth` = 2, más lo que retengan las K réplicas); no se ha medido el consumo real del proceso.
- No se prueban series con fotogramas corruptos reales ni con hilos más allá de K = 2 en las series reales (los K mayores se prueban en los tests con una fuente falsa).
- `-fsanitize=thread` no está disponible en las toolchains MinGW; el análisis de carreras queda para Linux (issue 27).

## Cómo repetirlo

```
cmake -S . -B <build> -DDEGORAS_BUILD_BENCH=ON -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=<toolchain vcpkg ucrt64 o clang64>
cmake --build <build> --target BM_ReadAhead
<build>/prototypes/bench/BM_ReadAhead <carpeta_serie> ASI585MC|ASI2600MM [--k N] [--max N] [--vueltas N] [--carga N] [--carga-antes 1]
<build>/prototypes/bench/BM_LecturaPng <carpeta_serie> --pasadas 2     # banco de la parte 1, para comparar en la misma sesión
```
