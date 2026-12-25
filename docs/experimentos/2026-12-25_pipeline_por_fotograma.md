# Pipeline por fotograma (parte B)

- **Fecha:** 2026-12-25 · **Autor:** Juan (equipo de imagen y apuntado) · **Issue:** 18 (#42)
- **Pregunta:** ¿Reproduce `core::Pipeline` el flujo de un fotograma de `docs/diseno/arquitectura.md` §4 (lectura, detección, conversión con `calibration`, señales externas, máquina de estados y `FrameResult`) sin lanzar nunca y con un coste propio despreciable frente a los ~100 ms por fotograma?
- **Resultado esperado:** estados, vectores en píxeles y en arcsec y `FrameResult` iguales a los calculados a mano para una secuencia conocida; coste de microsegundos por paso, porque el pipeline solo suma conversiones de coordenadas y copias de estructuras pequeñas.

## Técnica

Un paso por llamada, sin hilos: `read()` de la fuente → detector (estrategia, `arquitectura.md` §5.2) → `calibration::to_deviation` → lectura de `mount_signal` y de `laser_firing` → `TrackingMachine::step` → `FrameResult` (con `far_from_center`, métricas del objetivo, estrellas y haz láser). La calibración se enlaza con la serie al abrir (`bind`). Cualquier excepción del detector se convierte en «sin candidata» con aviso; cualquier otra publica un resultado con sesión `Failed` (`arquitectura.md` §7).

## Parámetros

M = 3, N = 4, S = 3, holdoff = 2, timeout de inestabilidad = 12 y J = 5″ (valores de prueba de `estados.md` §4.5). Calibración real de `config/calibration.json` (ASI585MC: 0,0758″/px, giro 1,0°, referencia `sensor_center`).

## Datos usados

Sintéticos: fotogramas vacíos en memoria con hora conocida (periodo de 250 ms), un detector que devuelve lo que el test le dice por índice de fotograma y una fuente guionizada para `Corrupt`, `Timeout`, saltos de índice y `Fatal`. No hay imágenes reales.

## Métrica

- Igualdad con el resultado esperado: estado, `age_frames`, causa de pérdida, `dx_px`, `dy_px` y arcsec (calculados a mano con `calibracion.md` §2.2, sin llamar a la librería), y claves del JSON.
- Ausencia de excepciones con detector que lanza, centroides no finitos y configuración incompleta.
- Coste: tiempo medio por paso con 20 000 fotogramas.

## Resultado

| Caso | Valor |
| --- | --- |
| Secuencia conocida de 14 fotogramas (Searching → Tracking → Lost → Tracking) | estados, vectores y JSON del paso 2 según lo esperado |
| Calibración `Missing`, `Mismatch`, `ReferenceUnusable`, `InvalidOptions` | solo píxeles, con el estado y el aviso correspondientes |
| `MismatchAccepted` | arcsec publicados y marcados como no fiables |
| Señal de montura activa a mitad de la secuencia | `Unstable` con `MountSignal`, `Held`, y vuelta a `Tracking` tras holdoff y S estables |
| `Corrupt`, `Timeout`, `EndOfSource`, `Fatal` | según `estados.md` §8 filas 6, 7, 10 y 11 |
| Detector que lanza; centroide NaN o infinito | sin excepción; tratado como sin candidata |

## Comparación con lo esperado

Coincide.

## Coste por fotograma

≈ 0,6 µs por paso en ucrt64 (-O3) con el detector de prueba y fuente en memoria. Es el coste del pipeline sin detector real ni lectura de PNG: el presupuesto de ~100 ms lo consumirán la lectura (`arquitectura.md` §6.5) y los detectores de las issues 19 y 20. Se mide con `IT_PipelineSequence`, que imprime la línea «coste: …».

## Decisión

Elegida: pipeline sin hilos, con detector no `noexcept` envuelto en try/catch (SUPUESTO documentado en la PR).

## Limitaciones

- No hay detectores reales ni preprocesado: las banderas de emborronamiento y cambio global las da el detector.
- La elevación es un valor fijo de la configuración (ni SuperNOVAS ni encoder todavía).
- `reference.radius_px` queda vacío: `BoundCalibration` no expone el radio del diafragma.

## Cómo repetirlo

```
ctest -R "Pipeline"
```
