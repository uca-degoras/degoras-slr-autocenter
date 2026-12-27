# prototypes/python

Issue 27 (detección y centroide del satélite), en `prototipo_satelite/`: [qué se usa, qué se descartó y cómo repetir las pruebas](../../docs/experimentos/2026-12-26_deteccion_satelite.md).

Pruebas rápidas de filtros y algoritmos en Python. No forman parte del producto. Cada script indica qué prueba y enlaza su entrada del registro de experimentos.

## Scripts

- `calibracion_oraculo.py` (issue 29): calcula los valores esperados de los tests de `libs/calibration` (`docs/diseno/calibracion.md` §14: tests 1, 2, 3, 6, 8, 11 y 15) a partir de `config/calibration.json`, y los compara con las cifras escritas en el documento. Solo biblioteca estándar. Uso, desde la raíz: `python -X utf8 -I prototypes/python/calibracion_oraculo.py` (código de salida 1 si alguna cifra no coincide). Es una prueba, no código del producto.
