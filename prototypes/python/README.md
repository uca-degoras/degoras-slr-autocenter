# prototypes/python

Issue 27 (detección y centroide del satélite), en `prototipo_satelite/`: [qué se usa, qué se descartó y cómo repetir las pruebas](../../docs/experimentos/2026-12-26_deteccion_satelite.md).

Pruebas rápidas de filtros y algoritmos en Python. No forman parte del producto. Cada script indica qué prueba y enlaza su entrada del registro de experimentos.

## Scripts

- Comparación del modo satélite en C++ con el prototipo (issue 20, #44), en `prototipo_satelite/pruebas/`. Resultados y márgenes: [registro del 02/01](../../docs/experimentos/2027-01-02_modo_satelite_cpp.md).
  - `generar_referencias_cpp.py`: pasa el prototipo por escenas pequeñas y guarda sus resultados en `tests/data/satelite`. Son los valores esperados de los tests de `libs/core`. Hay que repetirlo si cambia el prototipo. Uso: `python -X utf8 prototypes/python/prototipo_satelite/pruebas/generar_referencias_cpp.py`.
  - `comparar_cpp.py`: genera las series sintéticas del registro del 26/12, las pasa por Python y por C++ y compara fotograma a fotograma la detección, el error y el coste. Necesita el banco de abajo. Uso: `python -X utf8 prototypes/python/prototipo_satelite/pruebas/comparar_cpp.py <salida> --banco <build>/prototypes/bench/BM_DeteccionSatelite.exe --dll <carpetas con las DLL>`.
  - `prototypes/bench/BM_DeteccionSatelite.cpp`: el banco en C++. Pasa una serie PNG por `SatelliteDetector` y escribe una línea JSON por fotograma. Se compila con `-DDEGORAS_BUILD_BENCH=ON` y no es un test. Uso: `BM_DeteccionSatelite <carpeta_png> --camara RASA|585MC [--pipeline]`.
- `calibracion_oraculo.py` (issue 29): calcula los valores esperados de los tests de `libs/calibration` (`docs/diseno/calibracion.md` §14: tests 1, 2, 3, 6, 8, 11 y 15) a partir de `config/calibration.json`, y los compara con las cifras escritas en el documento. Solo biblioteca estándar. Uso, desde la raíz: `python -X utf8 -I prototypes/python/calibracion_oraculo.py` (código de salida 1 si alguna cifra no coincide). Es una prueba, no código del producto.
