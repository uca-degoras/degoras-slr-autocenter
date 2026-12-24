# libs/astrometry

Módulo de astrometría topocéntrica en C++20 sin excepciones (`noexcept`) basado en **SuperNOVAS v1.8.0** para la estación SLR SFEL.

## Uso

- **`HorizontalSolver`:** incluye `"degoras/astrometry/horizontal_solver.hpp"` y configúralo con la posición del observatorio (`dpot::pointing::sfelSite()`), meteorología local opcional (`WeatherSample`) y un par de muestras IERS EOP (`EopSample`) que acoten la época UTC del fotograma.
- **`PlateSolver`:** incluye `"degoras/astrometry/plate_solver.hpp"` (o `"degoras/astrometry/astrometry.hpp"`) para resolver la transformación placa–cielo (issue 19) a partir de las estrellas de catálogo y el marco preparado.

## Dependencias

* SuperNOVAS v1.8.0 (`REDUCED_ACCURACY`).
* `libs/dpot` (tipos `UtcTime`, `Site` y utilidad `sfelSite()`).

## Compilación y tests

```bash
cmake -S . -B /s/bt/autocenter-ucrt64 -G Ninja
cmake --build /s/bt/autocenter-ucrt64
ctest --test-dir /s/bt/autocenter-ucrt64 -R "Astrometry|PlateSolver" -V
```