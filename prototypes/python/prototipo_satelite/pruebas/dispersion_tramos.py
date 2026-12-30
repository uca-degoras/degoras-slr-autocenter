"""
Dispersión de las posiciones confirmadas de una serie, partida en dos tramos (E5).

Sirve cuando la montura cambia de campo a mitad de la serie: la dispersión de la serie entera mezcla entonces objetos
distintos. Imprime también los fotogramas del primer tramo en los que los algoritmos no coinciden.

  python prototypes/python/prototipo_satelite/pruebas/dispersion_tramos.py <registro/serie.csv> <último fotograma del primer tramo>
"""

from __future__ import annotations

import csv
import sys

import numpy as np


def main() -> None:
    ruta, corte = sys.argv[1], int(sys.argv[2])
    d: dict[str, dict[int, tuple]] = {}
    with open(ruta, encoding="utf-8") as f:
        for _, _, alg, i, _, estado, x, y in csv.reader(f):
            d.setdefault(alg, {})[int(i)] = (estado, float(x), float(y)) if x else (estado, None, None)
    for alg, v in d.items():
        for nombre, dentro in (("primer tramo", lambda i: i <= corte), ("resto", lambda i: i > corte)):
            p = np.array([v[i][1:] for i in sorted(v) if dentro(i) and v[i][0] == "confirmado"])
            if not len(p):
                print(f"{alg:10s} {nombre}: sin confirmados")
                continue
            dist = np.hypot(*(p - np.median(p, axis=0)).T)
            print(f"{alg:10s} {nombre}: {len(p)} confirmados, dispersión {np.median(dist):.2f} px, máximo {dist.max():.1f} px")
    algs = list(d)
    for i in sorted(d[algs[0]]):
        if i <= corte and len({d[a][i] for a in algs}) > 1:
            print(f"fotograma {i}: " + "; ".join(f"{a} {d[a][i]}" for a in algs))


if __name__ == "__main__":
    main()
