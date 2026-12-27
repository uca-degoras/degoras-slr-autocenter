# libs/astrometry

Módulo de astrometría topocéntrica en C++20 sin excepciones (`noexcept`) basado en **SuperNOVAS v1.8.0** para la estación SLR SFEL.

## Uso

Incluye `"degoras/astrometry/horizontal_solver.hpp"` y configura `HorizontalSolver` con la posición del observatorio (`dpot::pointing::sfelSite()`), meteorología local opcional (`WeatherSample`) y un par de muestras IERS EOP (`EopSample`) que acoten la época UTC del fotograma.

## Dependencias

* SuperNOVAS v1.8.0 (`REDUCED_ACCURACY`).
* `libs/dpot` (tipos `UtcTime`, `Site` y utilidad `sfelSite()`).

## Compilación y tests

```bash
cmake -S . -B /s/bt/autocenter-ucrt64 -G Ninja
cmake --build /s/bt/autocenter-ucrt64
ctest --test-dir /s/bt/autocenter-ucrt64 -R "Astrometry" -V
```