"""
PRUEBA - arreglo del fallo "haz lejos": el cálculo del movimiento de las estrellas toma trozos
del haz por estrellas y el detector cree que la montura maniobra. Aquí se quitan de la lista
las que caen en la región del haz antes de votar (satelite_orientado.posiciones_sin_haz).
No modifica satelite_estatico.py.

  python prototypes/python/prototipo_satelite/pruebas/rasa_sin_haz_en_campo.py [--procesos 8]

Compara 'actual' y 'arreglado' en las sintéticas con haz lejos, sin haz y cerca.
"""

from __future__ import annotations

import argparse
import sys
import tempfile
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bateria_sinteticas as bat  # noqa: E402
from satelite_orientado import posiciones_sin_haz  # noqa: E402  (también lo usan los otros scripts)

menu, sat = bat.menu, bat.menu.sat
_original = sat.posiciones_brillantes


def una(tarea):
    version, haz, snr, semilla, temporal = tarea
    sat.posiciones_brillantes = posiciones_sin_haz if version == "arreglado" else _original
    bat.PLAN["RASA"]["algoritmos"] = ["actual"]
    carpeta = Path(temporal) / version
    carpeta.mkdir(exist_ok=True)
    _, filas = bat.una_serie(("RASA", "normal", haz, snr, semilla, str(carpeta)))
    return version, haz, snr, filas


def main() -> None:
    ap = argparse.ArgumentParser(description="Comparación del arreglo del haz en el campo.")
    ap.add_argument("--procesos", type=int, default=8)
    args = ap.parse_args()
    res = defaultdict(list)
    with tempfile.TemporaryDirectory() as temporal, ProcessPoolExecutor(args.procesos) as ex:
        tareas = [(v, h, q, s, temporal) for v in ("actual", "arreglado") for h in ("lejos", "sin", "cerca")
                  for q in (0, 8, 15) for s in (102, 1)]
        for version, haz, snr, filas in ex.map(una, tareas):
            res[haz, snr, version] += filas
    print("haz    SNR  versión     VP  VN  FP  FN")
    for clave in sorted(res):
        vp, vn, fp, fn = bat.cuenta(res[clave])[:4]
        print(f"{clave[0]:6s} {clave[1]:3g}  {clave[2]:10s} {vp:3d} {vn:3d} {fp:3d} {fn:3d}")


if __name__ == "__main__":
    main()
