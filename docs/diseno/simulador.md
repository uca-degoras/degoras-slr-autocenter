# Diseño del simulador «en vivo»

**Estado:** borrador para revisión. Las decisiones del 26/12/2026 van como **[Decidido]** (§11); el resto de lo que se propone va como **[Propuesta]**.
**Issue:** «Simulador "en vivo"» (issue 23 de `docs/plan-issues.md`). Depende de la 11 (`PngSequenceSource`), la 12 (`PacedSource`) y la 13 (generador de series sintéticas). Lo usarán la CLI (issue 21) y la GUI (issue 22).
**Requisito que cubre:** `docs/contexto_proyecto.md` §5 (entrada; tiempo real del operador) y §8.2 (`frame_source`).
**Datos de partida:** `docs/experimentos/2026-12-26_lectura_png_tamano_real.md` (coste medido de leer un PNG a tamaño real).

## Cómo leer este documento

Cada decisión lleva una etiqueta, según `docs/diseno/README.md`:

- **[Decidido]**: lo ha decidido Juan de forma explícita (o ya lo fija otro contrato, que se cita).
- **[Propuesta]**: pendiente de decidir; se da con sus alternativas.
- **SUPUESTO**: depende de algo no confirmado o no comprobado; se indica cómo resolverlo.
- **Requisito (ROA, fecha)**: lo ha pedido o respondido el ROA.

Una etiqueta dentro de un párrafo o de una fila prevalece sobre la del párrafo o la fila que la contiene. Todo el pseudocódigo es C++20 sin compilar; los nombres son provisionales.

---

## 1. Qué es el simulador y qué no

**Objetivo (plan, issue 23).** Reproducir series reales o sintéticas a la **cadencia real de la cámara** (0,285 s RASA, 0,240 s SFEL, o el periodo configurado) como si fuera la cámara en directo, con la opción de **inyectar incidencias** (blanco perdido, imagen negra, fotogramas corruptos, señal de montura) de forma **reproducible** (semilla fija), y que se pueda usar desde la CLI y la GUI.

**Qué no es.**

- **No genera imágenes.** El generador de series sintéticas (`prototypes/python/generar_sinteticas.py`) sigue siendo una herramienta aparte, fuera de línea. El simulador reproduce lo que ya está en disco.
- **No es una cámara.** No simula la exposición, la ganancia ni el enlace con DegorasZwoASI. Entrega `Frame`s por la misma interfaz `FrameSource` que usará la cámara real (`fuente_fotogramas.md` §4), así que el resto de la aplicación no distingue una de otra.
- **No cambia el contrato de `FrameSource`.** Todo lo que se propone son decoradores de esa interfaz y una fábrica que los compone.

## 2. Qué existe ya y qué falta

| Pieza (ya implementada) | Qué hace | Qué le falta para ser un simulador |
|---|---|---|
| `PngSequenceSource` | Lee una carpeta de PNG con sus `.txt`; síncrona (`read_ahead` = 0); admite `skip_to` | Entrega a la velocidad del disco y de la decodificación, no a la de la cámara; coste medido con series reales de ≈ 70 ms (SFEL) y ≈ 310 ms (RASA) por fotograma |
| `PacedSource` (`Realtime`) | Fija el ritmo fuera de la fuente: espera, y si va retrasada salta fotogramas (`dropped`) | No puede dar la cadencia si leer un fotograma cuesta más que el periodo; no inyecta nada |
| `MemoryFrameSource` | Sirve una lista de `Frame` ya construidos | Hay que construirlos antes (memoria: 17 MB por fotograma SFEL, 52 MB RASA) |
| `make_scripted_mount` (`mount_signal`) | Señal de montura por fichero de eventos, por hora UTC o por índice (`senales_externas.md` §6b) | Alguien tiene que escribir ese fichero a la vez que el escenario |

**Lo que falta es poco y se puede componer: no hace falta una fuente nueva que lea PNG.** **[Propuesta]** Cuatro piezas nuevas, todas decoradores de `FrameSource` salvo la fábrica, en un módulo nuevo `libs/simulator` (`degoras::simulator`, sin Qt) que depende solo de `frame_source` y `mount_signal` (§7):

1. `ReadAheadSource`: decodifica por adelantado en uno o más hilos (§4).
2. `IncidentSource`: inyecta las incidencias por índice de fotograma (§5).
3. Un lector de **escenarios** (§6).
4. `make_simulator()`: compone la cadena y la señal de montura (§7).

La cadena, de dentro hacia fuera:

```
PngSequenceSource ─► [LoopSource] ─► ReadAheadSource ─► IncidentSource ─► PacedSource(Realtime) ─► Pipeline / Session
   (existente)       (nueva, §6)       (nueva, §4)         (nueva, §5)        (existente)
                                                  make_scripted_mount_from_text ─────────► Pipeline (señal de montura)
```

`PngSequenceSource` y `LoopSource` (esta solo con `--loop`) forman **una réplica**: la lectura anticipada crea K y reparte los índices entre ellas. Con la serie precargada (§4.3) no hay réplicas: `MemoryFrameSource ─► [LoopSource] ─► IncidentSource ─► PacedSource`.

**Por qué en ese orden.** Las incidencias van **debajo** del `PacedSource` y se aplican **por índice** (no por número de llamada): así, un fotograma saltado por el ritmo no cambia qué incidencia le toca a los demás, y la secuencia de incidencias es la misma en `Fast` y en `Realtime`. El efecto es el mismo que ya fija el contrato para la corrupción: en `Realtime`, la de un fotograma saltado no se ve (`fuente_fotogramas.md` §5, ya **[Decidido]**). La lectura anticipada va lo más cerca posible del disco, que es lo que tiene que ocultar. **[Decidido, 26/12/2026]** El bucle va **debajo** de la lectura anticipada, en cada réplica: `skip_to(i)` se traduce a `i mod N` y la lectura anticipada no se entera de que hay bucle, así que el primer fotograma de cada vuelta se decodifica por adelantado como los demás y no hay salto al dar la vuelta (la primera versión cerraba y reabría toda la cadena en cada vuelta y el primer fotograma de cada una llegaba tarde: 68 ms en la SFEL y 206 ms en la RASA, `docs/experimentos/2026-12-26_lectura_anticipada_simulador.md`).

**Alternativas descartadas** (todas **[Propuesta]**):

- *Una `SimulatorSource` monolítica que lea, dé el ritmo e inyecte*: duplica `PngSequenceSource` y `PacedSource`, y cada corrección de una habría que repetirla en la otra.
- *Meter la inyección en `PacedSource`*: mezcla dos responsabilidades (el ritmo y los fallos) y obliga a que lo use quien solo quiere ritmo.
- *Inyectar en el pipeline o en la sesión*: el pipeline dejaría de probarse con la interfaz real; una incidencia de fuente tiene que llegar como la verá la cámara real (`ReadResult::Corrupt`, `Timeout`...).

## 3. Qué tiene que cumplir

| # | Requisito | De dónde sale |
|---|---|---|
| R1 | Entrega un fotograma cada 0,285 s (RASA) o 0,240 s (SFEL), o el periodo configurado, sin descartar fotogramas por culpa de la lectura | Plan, issue 23 |
| R2 | Incidencias configurables y **reproducibles** (misma semilla y escenario → misma secuencia) | Plan, issue 23 |
| R3 | Sin Qt y sin APIs de Windows; ninguna operación lanza (errores como valores) | reglas del proyecto, `arquitectura.md` §7 |
| R4 | `request_stop()` despierta cualquier espera y para los hilos internos sin `detach` (`join`) | `fuente_fotogramas.md` §4; `arquitectura.md` D11 |
| R5 | Memoria acotada y conocida de antemano | `arquitectura.md` §6.5 |
| R6 | Misma interfaz que la cámara: el simulador es un `FrameSource` más | `fuente_fotogramas.md` §1 |

## 4. Cómo cumple la cadencia con el coste medido (R1)

### 4.1 Lo medido

Lectura de un PNG RAW8 a tamaño completo con **series reales** de la noche del 28/10/2026 (dos de cada cámara, 50 fotogramas cada una; 100 lecturas por serie y fase), Release, ucrt64 y clang64, en un portátil con una CPU híbrida de 16 hilos (el benchmark usa uno). Detalle, fases y salvedades en `docs/experimentos/2026-12-26_lectura_png_tamano_real.md`:

| Cámara | Periodo | `PngSequenceSource::read`, media (p95 / máx.), clang64 | ucrt64 | Veces el periodo (media) |
|---|---|---|---|---|
| ASI585MC, 3840×2160 (PNG de 8,3 MB) | 240 ms | 69 ms (73–75 / 76–78) | 58–80 ms (95–103 / 107–181) | 0,24–0,33 |
| ASI2600MM, 6248×4176 (PNG de 26,1 MB) | 285 ms | 309–315 ms (320–327 / 350–354) | 311 ms (326–331 / 345–354) | 1,08–1,11 |

**Cuatro conclusiones.**

1. **SFEL: la lectura síncrona cabe en el periodo** (≈ 30 % de 240 ms), pero se **suma** al procesado dentro del mismo hilo (`arquitectura.md` §6.5), cuyo presupuesto es ~100 ms: 70 ms de lectura dejan 30 ms para todo lo demás.
2. **RASA: la lectura sola ya supera el periodo** (≈ 1,1 veces). Con lectura síncrona no se puede mantener 285 ms por fotograma aunque el procesado fuese gratis, y con una sola lectura anticipada (A, §4.2) tampoco: el ritmo lo marca `max(lectura, procesado)` = 310 ms.
3. **Los PNG reales pesan casi un byte por píxel** (8,3 MB para 8,29 Mpx; 26,1 MB para 26,09 Mpx): apenas se comprimen (imágenes con ruido). Por eso el coste es el de decodificar y desplegar 26 Mpx, no el de un «PNG comprimido» típico. Una serie sintética de 60 fotogramas generada con el script del proyecto pesa la mitad (0,6 B/px) y **tarda más** en decodificarse (165 y 490 ms): **la compresión de una imagen sintética no es la de una real**, y aquí el error iba en sentido contrario al que se temía.
4. **La extrapolación del 24/12** (110 ms SFEL y 340 ms RASA, lineal en los píxeles a partir de recortes de 512×512) **acertó para la RASA** (310 ms medidos, un 9 % menos) y **sobrestimó la SFEL** (70 ms medidos frente a 110).

### 4.2 Opciones

| Opción | Cómo cumple R1 | Coste | Límites |
|---|---|---|---|
| **A. Lectura anticipada, 1 hilo** (`read_ahead` ≥ 1, `arquitectura.md` §6.5) | Solapa lectura y procesado: el ritmo lo marca `max(lectura, procesado)` | 1 hilo, `read_ahead` fotogramas de memoria | Sirve para la SFEL (≈ 70 ms frente a 240 ms) y libera el presupuesto de ~100 ms para el procesado; **no** para la RASA, cuya lectura sola (≈ 310 ms) supera el periodo (285 ms) |
| **B. Lectura anticipada con K hilos** (réplicas de la fuente, §4.3) | K fotogramas decodificados a la vez: el rendimiento es ≈ lectura / K | K hilos, ≈ K + `read_ahead` fotogramas de memoria | Medido con `loadFrame` en K hilos a la vez (rendimiento, tiempo por fotograma): SFEL 42 ms con 2 hilos y 24 con 4; RASA 180 ms con 2 hilos (63 % de 285 ms) y 90–100 ms con 4 (una medida atípica dio 51 ms). Con las series sintéticas, 8 hilos ya no mejoraban a 4: la CPU mezcla núcleos de rendimiento y de eficiencia |
| **C. Precarga en memoria** (`MemoryFrameSource` rellenada al abrir) | Entrega desde memoria: cadencia exacta, sin decodificar en directo | Arranque = decodificar toda la serie; memoria = N × 17 MB (SFEL) o N × 52 MB (RASA): 60 fotogramas son 1,0 GB y 3,1 GB | Series cortas; el arranque supera los 4–5 s aceptables (contexto §5) en cuanto N es de unas decenas; no reutiliza código nuevo |
| **D. Formato sin compresión en disco** (RAW8 plano) | Leer + pasar a 16 bits: 6–10 ms (SFEL) y 19–33 ms (RASA) | Un paso previo que convierta la serie; 8,3 y 26,1 MB por fotograma en disco (los mismos que el PNG real, que casi no comprime) | Otro formato que mantener y documentar; los `.txt` y la hora tendrían que seguir saliendo de `PngSequenceSource`, así que habría que tocar la fuente |

### 4.3 Propuesta y decisión

**[Decidido, 26/12/2026]** Lectura anticipada con K réplicas (B) y buffer de reordenación, como decorador `ReadAheadSource` y **no** dentro de `PngSequenceSource`, porque un solo hilo no llega en la RASA (≈ 310 ms > 285 ms).

**[Decidido, 26/12/2026] K automático.** Al abrir, el simulador mide cuánto tarda la decodificación de unos pocos fotogramas de la propia serie y fija **K = ⌈tiempo / periodo⌉ + 1**, con un **máximo configurable**. `--read-ahead K` fuerza el valor y desactiva la medida. Con los números del registro de la parte 1: SFEL ≈ 70 ms / 240 ms → K = 2; RASA ≈ 310 ms / 285 ms → K = 3 (≈ 100 ms de rendimiento, el 36 % del periodo); en la sesión de la implementación la decodificación de la RASA midió ≈ 145 ms y salió K = 2. **K = 2 aguanta mientras la decodificación no pase de 2 periodos** (con K réplicas el rendimiento es decodificación / K, que cabe en un periodo si decodificación ≤ K × periodo); **el +1 de la fórmula es margen** para el procesado que compite por los núcleos y para la variabilidad. La medida inicial cuesta unos fotogramas de lectura (≈ 1 s con la RASA) y cabe en los 4–5 s de arranque aceptables (contexto §5).

**[Propuesta]** (sin decidir): medir **3 fotogramas** (el primero se descarta como calentamiento de la caché de ficheros y se usa la mediana de los demás, SUPUESTO) y máximo por defecto de K = 4 (SUPUESTO; la memoria crece como K + `depth`). C (precarga) como opción para demostraciones cortas; D descartada en la primera versión (plan B si B no basta). K y los márgenes salen de una sola CPU, de dos sesiones por cámara y de un PC con carga variable (el registro lo detalla): hay que confirmarlos en el equipo de la estación.

**Cómo se hace B sin tocar `PngSequenceSource`.** `PngSequenceSource` ya admite `skip_to` (solo hacia delante, sin decodificar los intermedios). `ReadAheadSource` recibe una **fábrica** que crea réplicas de la fuente y reparte los índices por restos:

```cpp
struct ReadAheadConfig {
    std::size_t workers = 0;     // K; 0 = automático (§4.3), distinto de 0 lo fuerza
    std::size_t max_workers = 4; // tope del K automático
    std::size_t depth = 2;       // fotogramas ya decodificados esperando, como máximo (memoria acotada, R5)
    std::size_t probe_frames = 3;               // fotogramas de la medida del K automático
    std::shared_ptr<frame_source::Clock> clock; // reloj de esa medida (los tests inyectan uno controlado)
};

/// Decorador. Cada réplica abre su propia fuente y solo lee los índices i ≡ j (mod K): salta con skip_to hasta el
/// suyo y lee. Un buffer de reordenación entrega por orden de índice, así que read() devuelve lo mismo y en el
/// mismo orden que la fuente sin envolver (fuente_fotogramas.md §4: un solo consumidor).
class ReadAheadSource final : public FrameSource, public SkippableFrameSource {
public:
    using Factory = std::function<std::unique_ptr<FrameSource>()>;
    ReadAheadSource(Factory make_inner, ReadAheadConfig cfg);
    // FrameSource::* y skip_to: vacía lo anticipado y recoloca las réplicas (los fotogramas anticipados ya no valen).
};
```

- **Invariantes** (se prueban, §9): el contenido, el orden y los `index`, la hora y los avisos son idénticos a los de la fuente sin envolver; `delivered`, `corrupt` y `dropped` no cambian por usar la lectura anticipada (ya lo exigía `arquitectura.md` §6.5); `Corrupt` por hueco o por PNG ilegible llega con su `index`, sin atascar a los demás; `request_stop()` y `close()` paran y hacen `join` de todas las réplicas; un fallo `Fatal` de una réplica llega a `read()` en su turno.
- **Requisito sobre la fuente interior:** que ofrezca `skip_to` (`skipper() != nullptr`). Si no, `workers` se reduce a 1 y queda una sola réplica con un hilo, que es la opción A.
- **Diferencia con `arquitectura.md` §6.5 / D18.** Allí la lectura anticipada es un hilo **dentro** de `PngSequenceSource`. Aquí es un decorador **fuera**, con réplicas, porque así no se modifica la fuente fusionada y sirve también a la futura fuente de vídeo (AVI). **[Decidido, 26/12/2026]** (nota en D18).
- **SUPUESTO:** que varias réplicas de `PngSequenceSource` sobre la misma carpeta son seguras entre sí (solo leen ficheros y no comparten estado); se comprueba en el test de reordenación (§9).
- **Memoria (R5):** ≈ (`workers` + `depth`) fotogramas decodificados, 17 MB cada uno en la SFEL y 52 MB en la RASA; con `workers` = 2 y `depth` = 2 son 67 MB (SFEL) y 209 MB (RASA).

**Precarga (C).** Se hace sin clase nueva: `make_simulator` lee la serie en orden, con una sola `PngSequenceSource`, hasta `preload_max_mb` y entrega la lista a `MemoryFrameSource`. **[Decidido, 26/12/2026]** Con la precarga **K = 1 y no hay réplicas** (desde memoria no hay nada que decodificar por adelantado, y `MemoryFrameSource` no es saltable): si además se fuerza K, se avisa en `warnings` y se ignora. Si la serie no cabe, se rechaza con un mensaje claro en lugar de precargar a medias. Útil para demostraciones cortas en un equipo sin tiempo de CPU de sobra; el arranque cuesta decodificar la serie entera sin paralelismo. **[Decidido, 26/12/2026]** Para que no sorprenda, `make_simulator` **estima el tiempo** (número de fotogramas × decodificación medida de los primeros: se descarta el primero y se toma la mediana de los siguientes) y **avisa en `warnings` si pasa de 5 s** (`SimulatorOptions::preload_warn_ms`; el arranque aceptable es de 4–5 s, contexto §5). Es solo un aviso: la precarga sigue.

## 5. Incidencias (R2)

Todas se aplican en `IncidentSource`, **por índice de fotograma**, y salen igual en `Fast` y en `Realtime` (§2).

| Incidencia | Qué ve el núcleo | Cómo se produce | Para qué estado de `estados.md` sirve |
|---|---|---|---|
| **Blanco perdido: objeto ausente** | Fotogramas bien formados sin objeto | **Tramo de otra serie**: el escenario sustituye un rango de fotogramas por los de otra serie del mismo tamaño y cámara, generada sin objeto (`--satellite-snr 0`). Con la misma `--seed`, el campo de estrellas sale igual (las estrellas se sortean antes del bucle de fotogramas; se lee del código, no se ha comprobado a nivel de píxel), y el ruido de cada fotograma no tiene por qué coincidir | `Lost` tras `N` fotogramas sin detección; recuperación al volver |
| **Blanco perdido: objeto fuera de campo** | Ídem, con el objeto saliendo por el borde | Una serie generada con `--satellite-pos` y `--satellite-vel` que lo saquen del campo; se usa como tramo | Ídem, y `far_from_center` antes de perderlo |
| **Imagen negra** | Fotograma de ceros, mismo tamaño y metadatos | `IncidentSource` reemplaza el `image.px` de un fotograma real por ceros | Sin objeto; prueba la rama «fotograma válido sin estrellas» (`estados.md`) |
| **Fotograma corrupto** | `ReadStatus::Corrupt` con su `index`, sin imagen | `IncidentSource` devuelve `Corrupt` sin consultar a la fuente interior (no hace falta estropear ficheros: eso lo prueba `PngSequenceSource` con sus propios tests) | `Corrupt` como fotograma perdido (`fuente_fotogramas.md` §5) |
| **Salto (fotogramas que faltan)** | `Corrupt` por cada índice que falta, como un hueco en la numeración `NNNN` | `IncidentSource` devuelve `count` lecturas `Corrupt` seguidas | Igual que el anterior; el contrato ya fija un `Corrupt` por hueco (D12 de `fuente_fotogramas.md`) |
| **Parada de la cámara** | `read()` tarda más de lo normal; con `Realtime`, `Timeout` o fotogramas saltados | `IncidentSource` espera `ms` (con `request_stop()` despertándola) antes de entregar | Prueba de `Timeout` y de `dropped` |
| **Montura en tránsito / corte del enlace** | `mount_signal` activa, o `mount_link_lost` | Eventos de `make_scripted_mount_from_text` **por índice** (§6, `senales_externas.md` §6b), incluidos `link_down` y `link_up` | Filas 4, 8, 19, 20 y 21 de `estados.md` §8 |

**Qué no se simula** (queda fuera de la primera versión): saturación forzada (se obtiene con `--saturate` del generador, que es contenido de la serie), cambios de ganancia o exposición a mitad de serie (los `.txt` ya los traen en las series reales), y fallos `Fatal` (no tiene sentido inyectarlos a mano: se prueban en `frame_source`).

**Aleatoriedad y semilla.** El escenario puede ser **explícito** (lista de incidencias con su índice) o **aleatorio** (`random`: probabilidad por fotograma de cada tipo, a partir de una semilla). La semilla fija **solo** el escenario y no el contenido de las imágenes (el de las series sintéticas lo fija la `--seed` del generador, que se anota aparte).

- **Generador propio, no `<random>`.** Las distribuciones de la biblioteca estándar (`std::uniform_*_distribution`) **no están especificadas** y dan resultados distintos en MSVC, libstdc++ y libc++; el proyecto tiene que compilar con ucrt64, clang64 y Linux. **[Propuesta]** un generador pequeño y fijo (por ejemplo, `splitmix64`) y una conversión a probabilidad escrita a mano. Así, la misma semilla da la **misma** lista de incidencias en cualquier toolchain.
- **Se expande al abrir.** `make_simulator` convierte el escenario aleatorio en una **lista explícita** de incidencias antes de empezar y la devuelve (`SimulatorSetup::resolved`) para que el CLI la imprima o la guarde. Así una ejecución aleatoria se puede repetir con el fichero explícito aunque cambie el generador.

## 6. Formato del escenario

**[Propuesta]** JSON (ya es la salida del proyecto, `nlohmann-json` ya está en `calibration` y `result`; **no se añade ninguna dependencia**, y solo se usa dentro del `.cpp` del módulo, como en `calibration/load.cpp`). Una versión explícita (`"version": 1`); un fichero ilegible, con campos desconocidos o con incidencias fuera de rango no lanza: devuelve errores y el simulador no arranca (a diferencia de la señal de montura, que se queda `NotConfigured` con aviso, porque aquí no tiene sentido arrancar con otro escenario).

```json
{
  "version": 1,
  "series": "tests/data/sinteticas/585mc_muestra",
  "camera_id": "ASI585MC",
  "frame_period_ms": 240,
  "seed": 2301,
  "segments": [
    { "name": "sin_objeto", "series": "tests/data/sinteticas/585mc_sin_objeto" }
  ],
  "incidents": [
    { "at": 40,  "kind": "target_lost", "frames": 30, "segment": "sin_objeto" },
    { "at": 100, "kind": "black",       "frames": 3 },
    { "at": 120, "kind": "corrupt" },
    { "at": 150, "kind": "gap",         "frames": 5 },
    { "at": 180, "kind": "stall",       "ms": 1500 }
  ],
  "mount": [
    { "at": 60, "value": "active" },
    { "at": 75, "value": "inactive" },
    { "at": 200, "value": "link_down" },
    { "at": 210, "value": "link_up" }
  ],
  "random": { "corrupt_prob": 0.01, "black_prob": 0.005 }
}
```

- **Rutas [Decidido, 26/12/2026].** Las rutas relativas del escenario (`series` y las de `segments`) se toman respecto a la **carpeta del fichero de escenario**, no del directorio de trabajo; las absolutas, tal cual. (Un escenario cargado desde texto en memoria, sin fichero, deja las rutas como vienen.)
- **Periodo [Decidido, 26/12/2026].** Por este orden: 1. `frame_period_ms` del escenario, que manda siempre; 2. si no está, la **mediana de las diferencias entre las horas de la serie** (cada diferencia dividida por el salto de índice; hace falta al menos 3 fotogramas válidos, es decir, con hora propia: `frame_times.csv` o AVI; se leen como mucho 8 fotogramas, y si los 3 primeros no traen hora se deja de leer); 3. si tampoco, una **tabla única por cámara** (`default_frame_period`): ASI585MC 240 ms, ASI2600MM 285 ms, **SUPUESTO** pendiente de confirmar con el ROA (son las cifras del plan, issue 23; el `.txt` de ASICap no trae el periodo). `warnings` dice siempre de dónde salió. Sin ninguno de los tres, `make_simulator` no compone y lo explica.
- `at` es el **índice de fotograma** (el de `Frame::index`, desde 0 en el primer fotograma de la serie). `frames` es una duración en fotogramas. Los índices son siempre de fotograma, nunca horas, para que valgan con series sin hora fiable (`fuente_fotogramas.md` §2.3) y con velocidades distintas de la real.
- `mount` se **traduce** al texto de eventos por índice de `senales_externas.md` §6b (`mount, frame:60, active`); no se define otro formato. **[Decidido, 26/12/2026]** el texto se entrega directamente a una fábrica desde memoria de `libs/mount_signal`, `make_scripted_mount_from_text` (o nombre equivalente), **sin ficheros temporales**. Esa fábrica no existe hoy: hay que añadirla a `mount_signal` (junto a `make_scripted_mount(ruta)`, con el mismo analizador y las mismas reglas) en la PR de implementación.
- `segments` son series alternativas del **mismo tamaño y cámara** que la principal; el fotograma entregado en un tramo `target_lost` conserva el `index`, la hora y los metadatos de la serie principal y toma los píxeles del segmento (del mismo índice, módulo su longitud). **SUPUESTO:** dentro de un tramo, los píxeles de otra serie sirven; la hora de la serie principal y la del segmento no coinciden, y el simulador usa siempre la de la principal.
- `random` es opcional; sin él, las incidencias son solo las explícitas.
- **Semilla fija:** `seed` y el escenario bastan para reproducir; se imprime la lista resuelta (§5).

**Hora de los fotogramas simulados [Decidido, 26/12/2026].** Se entrega la hora **original de la serie** (`frame_times.csv`, carpeta de sesión o nombre), aunque se entreguen a la cadencia real y no coincida con el reloj de ese momento. **No se añade `TimeBasis::Simulated`**: el contrato de `frame_source` no cambia. (**SUPUESTO:** el pipeline solo necesita que la hora crezca con el índice.)

**Bucle de la serie [Decidido, 26/12/2026].** Opción `--loop`, **desactivada por defecto**: al llegar al final, la serie vuelve a empezar y `LoopSource` (debajo de la lectura anticipada, §2) reescribe `index` para que no retroceda: `skip_to(i)` se traduce a `i mod N` y la vuelta es `i / N`. Una serie de 60 fotogramas dura 14 s (SFEL) o 17 s (RASA) a la cadencia real. **Hora en bucle [Decidido, 26/12/2026]:** hora original + duración de la serie × número de vuelta (la primera vuelta es la 0), sin cambiar `basis` ni `quality`; al empezar cada vuelta se añade un aviso a `warnings`. **SUPUESTO:** la duración de la serie es (número de fotogramas × periodo), para que el primer fotograma de una vuelta siga al último de la anterior en un periodo. **Señal de montura con `--loop` [Decidido, 26/12/2026]:** un escenario por hora UTC solo se aplica en la primera vuelta; para bucles se recomiendan escenarios **por índice**, que sí se repiten en cada vuelta.

## 7. API para la CLI (issue 21) y la GUI (issue 22), sin Qt

**[Propuesta]** Módulo `libs/simulator`, `degoras::simulator`, dependencias: `frame_source` y `mount_signal` (y `nlohmann_json` dentro de un `.cpp`). `core` no depende de él. La CLI y la GUI sí.

```cpp
namespace degoras::simulator {

enum class IncidentKind { TargetLost, Black, Corrupt, Gap, Stall };

struct Incident {
    IncidentKind kind;
    std::uint64_t at = 0;              // índice de fotograma
    std::uint64_t frames = 1;          // duración, en fotogramas (TargetLost, Black, Gap)
    std::chrono::milliseconds stall{0};
    std::string segment;               // TargetLost: nombre del segmento
};

struct Scenario {                      // lo que dice el fichero (§6)
    std::string series;
    std::optional<std::string> camera_id;
    std::optional<std::chrono::milliseconds> frame_period;   // si falta, default_frame_period(camera_id)
    std::uint64_t seed = 0;
    std::vector<ScenarioSegment> segments;                          // nombre → carpeta
    std::vector<Incident> incidents;
    std::vector<ScenarioMountEvent> mount;   // índice y valor, como senales_externas.md §6b
    std::optional<RandomIncidents> random;
};

struct ScenarioLoad {
    std::optional<Scenario> scenario;  // vacío si hay errores
    std::vector<ScenarioIssue> errors;   // {where, message}: «$.incidents[2].at», «falta»
    std::vector<ScenarioIssue> warnings;
};
ScenarioLoad load_scenario(const std::filesystem::path& file) noexcept;   // rutas relativas: respecto a la carpeta del fichero
ScenarioLoad parse_scenario(std::string_view json, const std::filesystem::path& base_dir = {}) noexcept;

struct SimulatorOptions {
    frame_source::PaceMode mode = frame_source::PaceMode::Realtime;
    double speed = 1.0;                // 2.0 = doble velocidad (PacedSource::speed_factor)
    ReadAheadConfig read_ahead{};      // workers = 0: K automático (§4.3); distinto de 0: lo fuerza
    std::size_t max_workers = 4;       // máximo de K en automático (SUPUESTO de valor por defecto)
    bool loop = false;                 // --loop (§6)
    std::size_t preload_max_mb = 0;    // 0 = no precargar (§4.3); con precarga K = 1 y sin réplicas
    std::shared_ptr<frame_source::Clock> clock;   // reloj de PacedSource y de las paradas; nullptr = real (para los tests)
};

/// Lo que recibe el pipeline y lo que usa la interfaz para tocar el simulador en vivo.
class SimulatorControl {               // seguro desde cualquier hilo
public:
    virtual ~SimulatorControl() = default;
    /// Incidencia manual: se aplica a partir del siguiente fotograma que se lea (GUI: botones).
    virtual void inject(const Incident& incident) noexcept = 0;
    virtual void set_mount_active(bool active) noexcept = 0;   // delega en ManualControl de mount_signal
    virtual SimulatorStats stats() const noexcept = 0;         // incidencias aplicadas, por tipo
};

struct SimulatorSetup {
    std::unique_ptr<frame_source::FrameSource> source;       // → PipelineConfig::source
    std::unique_ptr<mount_signal::MountSignal> mount;        // → PipelineConfig::mount
    std::shared_ptr<SimulatorControl> control;
    std::vector<Incident> resolved;                          // lista final, ya sin aleatoriedad (§5)
    std::vector<std::string> warnings;
};
SimulatorSetup make_simulator(const Scenario& scenario, const SimulatorOptions& options) noexcept;

}   // namespace degoras::simulator
```

- **CLI (issue 21).** `--simulate <escenario.json>`, `--speed <x>`, `--read-ahead <K>` (fuerza K y desactiva la medida inicial), `--max-read-ahead <K>`, `--loop` y `--preload-mb <MB>`; la CLI llama a `load_scenario` y `make_simulator`, mete `source` y `mount` en `PipelineConfig` y deja la `Session` como siempre. Imprime la lista `resolved` al empezar y `SimulatorStats` y `SourceStats::dropped` al terminar. La salida de resultados y el código de salida no cambian (0 aunque se pierda el blanco, issue 21).
- **GUI (issue 22).** La GUI hace lo mismo y, además, conecta botones («perder blanco», «imagen negra», «fotograma corrupto», «montura en tránsito») a `SimulatorControl::inject` y `set_mount_active`. Esos botones son **no reproducibles** por naturaleza (los acciona una persona) y la GUI debe decirlo; para repetir una sesión, el escenario explícito. Qt solo vive en `apps/gui`: el módulo no sabe que existe.
- **Un solo `SimulatorSetup` por sesión.** La velocidad no se cambia en vivo (`PacedSource` la fija al construirse); para cambiarla se cierra y se abre otra sesión.
- **Estado y errores.** Un escenario inválido o una serie ilegible no lanzan: `make_simulator` devuelve `source` nulo y los motivos en `warnings`; quien llama debe comprobarlo. **[Propuesta]**: en lugar del puntero nulo que `make_scripted_mount` evita, aquí se prefiere fallar claro, porque no hay un valor por defecto razonable de «serie inexistente».

### 7.1 Supuestos de la implementación

**[Propuesta]** (lo que el diseño no fijaba y la implementación decidió; cada uno marcado como SUPUESTO en el código):

- El número de fotogramas de la serie, para expandir el escenario aleatorio y fijar la longitud de la vuelta, es el de ficheros `.PNG` de la carpeta, con numeración contigua desde el primero.
- Lectura anticipada: `depth` = 2; la medida de K usa 3 fotogramas (se descarta el primero y se toma la mediana de los demás); `open()` espera a tener K fotogramas decodificados para que `PacedSource` ancle su reloj con la serie ya en marcha (el arranque cuesta una decodificación).
- `max_workers` se repite en `ReadAheadConfig` (donde se usa) y en `SimulatorOptions` (donde lo pone la CLI); `make_simulator` copia el segundo en el primero. `SimulatorOptions::clock` se añade para que los tests controlen el tiempo.
- `LoopSource`: la duración de la serie es (número de fotogramas × periodo); la fuente interior solo salta hacia delante, así que cada réplica cierra y abre **su** `PngSequenceSource` (escanear la carpeta y validar cabeceras, sin decodificar) al cruzar de vuelta; la cadena de arriba no se reabre.
- Precedencia con varias incidencias en el mismo fotograma: Corrupt y Gap, luego TargetLost, luego Black; Stall se suma a cualquiera. Stall se aplica una vez por incidencia y vuelta.
- Black y TargetLost leen el fotograma real para conservar los metadatos y la hora, y sustituyen solo los píxeles (con coste de decodificación).
- Un segmento de otro tamaño que la serie, o ilegible, da `Corrupt` con aviso, no un fallo.
- Un escenario inválido o una serie ilegible: `source` nulo y los motivos en `warnings` (§7).
- `ReadAheadSource` tolera un `close()` desde otro hilo: un `read()` que esté esperando un fotograma devuelve `EndOfSource` («parada solicitada») en cuanto se cierra, en lugar de dormirse para siempre. Por contrato (`fuente_fotogramas.md` §4) `close()` lo llama el consumidor y solo `request_stop()` es seguro desde otro hilo; esto es una robustez añadida, no una garantía de la interfaz. `read()` antes de ningún `open()` (o tras uno fallido) sigue dando `Fatal`.
- `ReadAheadSource` es para fuentes de fichero, que no devuelven `Timeout` (`fuente_fotogramas.md` §4): si la fuente interior lo devuelve, la réplica lo entrega como `Fatal` con un mensaje claro y la serie termina ahí, en lugar de esperar o reintentar y ocultar el fallo.
- `IncidentSource` comprueba que la fuente interior entrega el fotograma pedido tras sincronizarla; si llega otro índice, `Fatal` con el motivo. Sus contadores `simulated_corrupt_` son atómicos (se leen desde otro hilo con `stats()`); el resto de su estado es del hilo consumidor.

## 8. Cuánto cuesta el propio simulador

Las incidencias son baratas (un índice y, a lo sumo, un fotograma de ceros: ≈ el coste de `memset` de 17 o 52 MB, **SUPUESTO**, no medido; es el mismo orden que el paso de 8 a 16 bits del registro). El coste está en la decodificación (§4), no en el decorador. Se medirá en el registro de la implementación (§10).

## 9. Cómo se probará

Todo con datos sintéticos de solución conocida, `Clock` inyectado y `MemoryFrameSource` donde se pueda; los PNG, si hacen falta, de `tests/data/sinteticas/` (512×512, 5 fotogramas) o generados en un directorio temporal.

| Qué | Prueba |
|---|---|
| Reproducibilidad (R2) | Mismo escenario y semilla → la misma lista `resolved`, y la misma secuencia de `ReadStatus` e `index`, en dos ejecuciones y en `Fast` y `Realtime` |
| Generador de números | La secuencia de una semilla coincide con unos valores fijos escritos en el test (si cambia el generador o el toolchain, falla) |
| Incidencias por índice | `IncidentSource` sobre `MemoryFrameSource`: cada incidencia afecta exactamente a su rango; con un `skip_to` por medio, la de los fotogramas restantes sigue igual |
| Cada tipo | `Corrupt` con `index` y sin imagen; `Black` con `image.px` a cero y `index`, hora y tamaño intactos; `Gap`: `count` `Corrupt`; `Stall`: la espera se interrumpe con `request_stop()`; `TargetLost`: píxeles del segmento y metadatos de la principal |
| Lectura anticipada | Mismo contenido, orden e `index` que la fuente sin envolver (comparación de resumen de píxeles) con K = 1, 2, 4; con `Corrupt` intercalado y un hueco; `skip_to` vacía lo anticipado; `request_stop()` y `close()` con un `read()` bloqueado; sin hilos huérfanos (conteo de hilos antes y después) |
| Cadencia (R1) | Reloj controlado y una fuente que tarda un tiempo fijo por fotograma (retardo simulado en el reloj, no con `sleep`, que en Windows redondea a ~15 ms): con K suficiente, `dropped` = 0 y un fotograma por periodo; con K = 1 y la lectura mayor que el periodo, `dropped` crece |
| Memoria (R5) | La cola no pasa de `depth`; la precarga rechaza una serie que no cabe en `preload_max_mb` |
| Escenario inválido | Fichero ilegible, versión desconocida, campo desconocido, incidencia fuera de rango, segmento de otro tamaño: `errors` con el motivo y sin excepciones |
| Señal de montura | Escenario con `mount`: la señal por guion da `Active` entre `at` y `at` y `link_lost` tras `link_down` (mismos casos que `senales_externas.md` §7) |
| Integración | Con `Pipeline`: serie con objeto → `Tracking`; tramo `target_lost` → `Lost` tras `N` fotogramas y recuperación; `black` y `corrupt` no cierran la sesión; montura activa → `Unstable` por señal. Aquí el detector es el de prueba (`ScriptedDetector`) o se compara con el `ground_truth.json` del generador |
| Robustez | Inyección de fallos y de excepciones en la fábrica de réplicas: nada escapa de las interfaces `noexcept` |
| Carreras | `-fsanitize=thread` sobre la lectura anticipada y `inject` desde otro hilo: **no disponible en MinGW**; queda para Linux (issue 27) |

**Qué se anota en el registro de la implementación** (`docs/experimentos/`, uno por técnica: lectura anticipada, incidencias): por serie y cámara, en `Fast` y en `Realtime`, con `read_ahead` = 0, 1 y K, y en ucrt64 y clang64: `read_ms` (media, mediana, p95, máximo) y `process_ms`; **cadencia efectiva** (fotogramas entregados por segundo frente al nominal) y **jitter** del intervalo de entrega (p95 de la desviación respecto al periodo); `SourceStats::dropped`; tiempo de arranque (apertura y precarga); memoria pico; CPU (hilos usados); y, para la reproducibilidad, el hash de la secuencia de estados e índices en dos ejecuciones.

## 10. Plan de implementación (otra PR, después de decidir)

1. `ReadAheadSource` con sus pruebas y medida de cadencia (la parte que mide si B cumple).
2. `IncidentSource` y el generador de números.
3. Lector de escenarios y `make_simulator`.
4. Integración en la CLI (issue 21) y en la GUI (issue 22).

## 11. Decisiones del 26/12/2026 y preguntas abiertas

**[Decidido, 26/12/2026]** (ya recogidas en el cuerpo del documento, en las secciones que se indican):

1. **Lectura anticipada como decorador `ReadAheadSource` con K réplicas y buffer de reordenación**, no dentro de `PngSequenceSource`, porque un solo hilo no llega en la RASA (≈ 310 ms > 285 ms) (§4.3).
2. **Hora de los fotogramas:** la original de la serie; no se añade `TimeBasis::Simulated` (§6).
3. **Señal de montura:** fábrica desde memoria en `libs/mount_signal` (`make_scripted_mount_from_text` o nombre equivalente), sin ficheros temporales (§6, §7).
4. **K automático:** al abrir se mide la decodificación de unos pocos fotogramas y K = ⌈tiempo / periodo⌉ + 1, con un máximo configurable; `--read-ahead` lo fuerza (§4.3, §7).
5. **Bucle de la serie** como opción `--loop`, desactivada por defecto (§6, §7), con hora original + duración × vuelta y aviso al empezar cada vuelta; con `--loop`, la montura por hora UTC solo vale en la primera vuelta y se recomiendan escenarios por índice (§6).

**Preguntas que siguen abiertas [Propuesta]:**

- **Más datos reales:** la medida de §4 usa dos sesiones de cada cámara de la misma noche (28/10/2026). Antes de fijar los valores por defecto conviene repetirla con otras exposiciones y ganancias (el ruido cambia cuánto comprime el PNG) y, sobre todo, **en el equipo de la estación**: aquí los tiempos varían entre ejecuciones por la CPU (registro de la medida).
- **Valores por defecto** del número de fotogramas que se miden para K y del máximo de K (§4.3).
