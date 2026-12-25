# Sesión en su hilo y tiempo por fotograma (parte C)

- **Fecha:** 2026-12-24 · **Autor:** Juan (equipo de imagen y apuntado) · **Issue:** 18 (#42)
- **Pregunta:** ¿Cuánto añade `core::Session` (hilo de procesado, entrega al sumidero y barrera de excepciones) al tiempo por fotograma, y para en un tiempo acotado cuando se pide la parada, también con la espera del ritmo `Realtime`?
- **Alcance:** la medida con el detector de prueba es **el coste de la infraestructura** (hilo, pipeline, máquina, resultado), no el del seguimiento real. El presupuesto de ~100 ms por fotograma **se valida con detectores reales** en las issues 19, 20 y 26.
- **Resultado esperado:** microsegundos por fotograma frente a los ~100 ms del presupuesto (contexto §5); parada en milisegundos, porque `request_stop()` despierta la espera de la fuente en trozos cortos (`fuente_fotogramas.md` §4).

## Técnica

`Session` lanza un `std::thread` que repite `Pipeline::step()` y entrega cada `FrameOutput` a un `ResultSink` hasta el fin de la serie, un fallo fatal o `request_stop()` (`arquitectura.md` §6.3). El pipeline mide, por paso, lo que tarda `source.read()` (esperas incluidas) y el resto del paso (detección, conversión, señales, máquina y resultado) con `std::chrono::steady_clock`; `Session` acumula media y máximo, y el test calcula la mediana con `Pipeline::step` directo. La entrega al sumidero queda fuera de ambas medidas.

## Parámetros

Serie de 20 000 fotogramas vacíos en `MemoryFrameSource` (ASI585MC, 3840×2160), calibración real de `config/calibration.json`, detector de prueba que devuelve el mismo centroide, parámetros de prueba de `estados.md` §4.5.

## Datos usados

Dos conjuntos:

1. Sintéticos en memoria: la lectura es un `shared_ptr` copiado, así que **no incluye decodificar un PNG**.
2. Las series sintéticas de `tests/data/sinteticas/` (`585mc_muestra` y `rasa_muestra`, 5 PNG de 512×512, RAW8, con su `.txt`) leídas con `PngSequenceSource`, 40 pasadas por serie (200 lecturas). Son recortes pequeños: **no representan el coste de las cámaras reales** (3840×2160 y 6248×4176; ~100 ms con 26 MP, sin verificar, `arquitectura.md` §6.5).

## Métrica

Tiempo por fotograma de lectura y de procesado (media, mediana y máximo); tiempo desde `request_stop()` hasta que el hilo termina; tiempo de procesado con un consumidor lento y sumidero «último gana».

## Resultado

ucrt64, -O3 (una ejecución; la dispersión entre ejecuciones es de décimas de microsegundo en la media):

| Medida | Media | Mediana | Máximo |
| --- | --- | --- | --- |
| `Pipeline::step`: lectura | 0,0001 ms | 0,0001 ms | 0,0048 ms |
| `Pipeline::step`: procesado | 0,0007 ms | 0,0006 ms | 0,0394 ms |
| `Session` (hilo propio): lectura | 0,0001 ms | — | 0,0110 ms |
| `Session` (hilo propio): procesado | 0,0005 ms | — | 0,0282 ms |

`PngSequenceSource` sobre `tests/data/sinteticas/` (ucrt64, -O3, detector de prueba):

| Serie (tamaño) | Medida | Media | Mediana | Máximo |
| --- | --- | --- | --- | --- |
| `585mc_muestra` (512×512) | lectura (PNG) | 3,59 ms | 3,26 ms | 16,3 ms |
| `585mc_muestra` (512×512) | procesado | 0,0074 ms | 0,0077 ms | 0,0186 ms |
| `rasa_muestra` (512×512) | lectura (PNG) | 3,36 ms | 3,16 ms | 11,5 ms |
| `rasa_muestra` (512×512) | procesado | 0,0057 ms | 0,0052 ms | 0,0211 ms |

Con 512×512 el procesado sigue siendo despreciable y la lectura (decodificar el PNG y leer su `.txt`) pasa a dominar. El tamaño del recorte no coincide con la serie de la cámara, así que el pipeline trabaja solo en píxeles; el coste de esa rama es del mismo orden.

Otros resultados:

- Parada a mitad de serie: ≈ 0,1 ms hasta que el hilo termina. Con `PacedSource` en `Realtime` y 10 s entre fotogramas, la parada tarda ≈ 0 ms: la espera no se agota, se interrumpe.
- 500 fotogramas con un consumidor que tarda 20 ms por resultado y sumidero «último gana»: el procesado acaba en ≈ 1,4 ms; el consumidor toma 2 resultados y el último llega. Con un sumidero que esperase al consumidor serían ≥ 10 s.
- Con un detector de 2 ms, el procesado medido sale de ≈ 16 ms por fotograma: en Windows `sleep_for` redondea a la resolución del temporizador (~15,6 ms), así que ese caso solo comprueba que la medida separa lectura y procesado, no el coste de un detector real.

## Comparación con lo esperado

Coincide: el núcleo añade microsegundos. El presupuesto de ~100 ms lo consumirán la lectura del PNG y los detectores (issues 19 y 20).

## Coste por fotograma

≈ 0,0007 ms de procesado y ≈ 0,0001 ms de lectura con fuente en memoria. `IT_SessionTiming` ya mide con `PngSequenceSource` sobre las series de `tests/data/`; para el tamaño real hay que apuntarlo a una carpeta de PNG de 3840×2160 o 6248×4176 (la decisión de la lectura anticipada de §6.5 se toma con esos números).

## Extrapolación a tamaño real (estimación, no medida)

**SUPUESTO:** el coste de leer un PNG crece de forma lineal con los píxeles. La compresión real de las imágenes del ROA (ruido, fondo del cielo, estrellas) puede cambiarlo, en uno u otro sentido; es solo un orden de magnitud.

- Lectura de PNG medida en las muestras de 512×512 (0,26 Mpx): ≈ 3,4 ms de media (≈ 13 ms por Mpx).
- Escalando de forma proporcional a los píxeles:

| Cámara | Tamaño | Píxeles | Lectura estimada | Periodo de la cámara |
| --- | --- | --- | --- | --- |
| ASI585MC | 3840×2160 | 8,3 Mpx | ≈ 110 ms | 240 ms |
| ASI2600MM | 6248×4176 | 26 Mpx | ≈ 340 ms | 285 ms |

- **Conclusión:** con ficheros PNG a tamaño completo, la decodificación sola podría superar el presupuesto de ~100 ms por fotograma y, en la RASA, el periodo de la cámara. En `Realtime` se descartarían fotogramas. No afecta a la operación real, donde las imágenes llegan en memoria desde DegorasZwoASI, pero sí a la demo con ficheros y al simulador (issue 23). Es el riesgo de `arquitectura.md` §6.5.
- **Pendiente:** medir con un PNG real a tamaño completo del pack del ROA (no está en el repositorio). Si se confirma, opciones para el simulador: decodificar por adelantado en un hilo de lectura (`read_ahead`, §6.5), cachear los fotogramas en memoria o usar un formato sin compresión.

## Decisión

`Session` con un solo hilo propio, órdenes por cola entre fotogramas y sumidero `LatestSink` para la GUI, tal como propone `arquitectura.md` §6.

## Limitaciones

- No hay medida con PNG del tamaño de las cámaras reales ni con un detector real: el presupuesto de ~100 ms se valida con detectores reales en las issues 19, 20 y 26.
- No se ha podido ejecutar `-fsanitize=thread`: ni GCC ni clang de MinGW lo soportan en Windows (falta `libtsan` y clang lo rechaza para el destino). Queda para Linux (issue 27).
- Los tiempos son de un solo ordenador y una sola ejecución.

## Cómo repetirlo

```
ctest -R "Session" --output-on-failure
S:/bt/r-ucrt64/libs/core/IT_SessionTiming.exe
```
