# Máquina de estados del seguimiento (parte A)

- **Fecha:** 2026-12-24 · **Autor:** Juan (equipo de imagen y apuntado) · **Issue:** 18 (#42)
- **Pregunta:** ¿Cumple la implementación de `tracking::TrackingMachine` la tabla de transiciones de `docs/diseno/estados.md` §8 y los invariantes I1 a I6 de §7.3, sin lanzar nunca y a un coste despreciable frente a los ~100 ms por fotograma?
- **Resultado esperado:** una transición por celda de la tabla, con los índices exactos de §13 (test 1), y un coste de microsegundos por paso: es una función pura de contadores, sin imágenes ni asignaciones grandes.

## Técnica

Función de transición pura (`estados.md` §2, D17): cada `StepInput` produce un `StepResult`; la máquina no lee relojes ni lanza hilos. Orden de evaluación en cada paso:

1. Reinicio (fila 12), que manda sobre todo lo demás.
2. Sesión terminada o error fatal (filas 10 y 11): el estado queda conservado.
3. Señal de montura (§6.1, §6.2): activa y sin corte del enlace es «activa»; su desactivación (por mensaje o por corte de más de `mount_link_timeout`) es el mismo evento (filas 19 y 21).
4. Clasificación del fotograma: candidata utilizable, salto respecto a la candidata anterior, emborronamiento, cambio global, huecos de índice.
5. Transición según el estado (`Searching` y `Lost` comparten la confirmación de §4.1).

Las candidatas con centroide o desvío no finitos se tratan como «sin candidata» y un cielo con valores no finitos se descarta (queda en píxeles), de modo que ningún `vector` publicado lleva NaN ni infinito (I6).

## Parámetros

Los valores de `docs/diseno/estados.md` §4.5, todos SUPUESTO a validar con datos reales. En las pruebas se usan M = 3, N = 4, S = 3, holdoff = 2, timeout de inestabilidad = 12, G = 2 y J = 5 ″ con escala 1 ″/px, distintos entre sí para que cada contador se distinga de los demás.

## Datos usados

Sintéticos, de solución conocida: secuencias de `StepInput` generadas en los tests (`libs/core/tests`), una señal de montura simulada por mensajes y por guion (`libs/mount_signal`) con reloj inyectado, y una secuencia aleatoria de 10⁶ pasos con semilla fija (20261224). No hay datos reales todavía: la elección de J, S y del timeout depende de las maniobras reales (§13, test 16).

## Métrica

- Aciertos: una comprobación por celda de la tabla de §8 (filas 1 a 21 × 4 estados).
- Invariantes I1 a I6, contadores no negativos y transiciones válidas, comprobados en **cada** paso de todas las pruebas.
- Cobertura de la prueba aleatoria: transiciones recorridas.
- Coste: tiempo medio por paso, medido con `UT_TrackingRobust` (incluye construir la entrada).

## Resultado

| Caso | Valor |
| --- | --- |
| Filas de §8 con prueba (todas las celdas) | 21 de 21 |
| Índices exactos de transición (M ∈ {1, 2, 3, 5}, N ∈ {1, 2, 4, 10}) | correctos |
| Prueba aleatoria (10⁶ pasos, semilla 20261224) | sin excepciones; I1 a I6 en cada paso |
| Transiciones recorridas en la prueba aleatoria | Searching→Tracking 2492; Tracking→Unstable 14842; Tracking→Lost 44; Unstable→Tracking 5329; Unstable→Lost 8671; Lost→Tracking 7254 |
| Integración con la señal simulada, fila 19 (mensajes) | Unstable en el fotograma 10, Settling en 15 a 17, Tracking en el 20 |
| Integración con la señal simulada, fila 21 (corte del enlace) | corte tras 1,25 s: mismo comportamiento que la desactivación; Tracking en el 20 |

## Comparación con lo esperado

Coincide. El coste medido es de unos 94 ns por paso en ucrt64 (-O3), incluida la construcción de la entrada: cuatro órdenes de magnitud por debajo del presupuesto de ~100 ms por fotograma.

## Coste por fotograma

≈ 0,0001 ms (94 ns) por paso en ucrt64. Se mide con `UT_TrackingRobust`, que imprime la línea «coste: … ns por paso». Medida en el equipo de desarrollo; no se ha repetido en el equipo del ROA.

## Decisión

Elegida: una sola máquina con parámetros por modo (D13). Los SUPUESTOS de la implementación están listados en la descripción de la PR y marcados en el código.

## Limitaciones

- No ejercita imágenes: la clasificación de emborronamiento y cambio global llega ya como banderas.
- Los valores de §4.5 no están validados con maniobras reales (§13, tests 13 y 16).
- Con la señal activa el reloj de inestabilidad no corre: una señal atascada deja el estado en `Unstable` indefinidamente (§12).

## Cómo repetirlo

```
ctest -R "Tracking"
```
