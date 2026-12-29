"""
PRUEBA - velocidad del objeto en la imagen, en las series reales de satélite de la RASA.

  python prototypes/python/prototipo_satelite/pruebas/velocidad_imagen.py <salida de E5>/registro <informe.md>

Lee las posiciones que guarda detecciones_reales_orientado.py (algoritmo 'detector') y ajusta una recta
a cada tramo de 20 fotogramas confirmados seguidos. La pendiente es la velocidad en px/fotograma: la
deriva lenta, no el temblor de un fotograma a otro. No hay posición verdadera: si el detector sigue
otra cosa, se mide la velocidad de esa otra cosa.
"""

from __future__ import annotations

import argparse
import csv
from pathlib import Path

import numpy as np

TRAMO, SALTO_MAX = 20, 10.0  # fotogramas; px entre dos seguidos para no mezclar objetos


def velocidades(filas: list) -> list[float]:
    tramos, actual = [], []
    for i, x, y in filas:
        if actual and (i != actual[-1][0] + 1 or np.hypot(x - actual[-1][1], y - actual[-1][2]) > SALTO_MAX):
            tramos.append(actual)
            actual = []
        actual.append((i, x, y))
    tramos.append(actual)
    v = []
    for t in tramos:
        for a in range(0, len(t) - TRAMO + 1, TRAMO):
            i, x, y = np.array(t[a:a + TRAMO]).T
            v.append(float(np.hypot(np.polyfit(i, x, 1)[0], np.polyfit(i, y, 1)[0])))
    return v


def main() -> None:
    ap = argparse.ArgumentParser(description="Velocidad del objeto en la imagen (series reales de satélite).")
    ap.add_argument("registro", type=Path)
    ap.add_argument("informe", type=Path)
    args = ap.parse_args()
    out = ["# Velocidad del objeto en la imagen, px/fotograma\n\n",
           "| Serie | Tramos | Mediana | Percentil 95 |\n|---|---|---|---|\n"]
    todas = []
    for f in sorted(args.registro.glob("*.csv")):
        if "STAR_" in f.name:
            continue
        with f.open(encoding="utf-8") as fh:
            filas = [(int(r[3]), float(r[6]), float(r[7])) for r in csv.reader(fh)
                     if len(r) > 7 and r[2] == "detector" and r[5] == "confirmado" and r[6]]
        v = velocidades(filas) if filas else []
        if v:
            todas += v
            out.append(f"| `{f.stem}` | {len(v)} | {np.median(v):.2f} | {np.percentile(v, 95):.2f} |\n")
    out.append(f"| **todas** | {len(todas)} | {np.median(todas):.2f} | {np.percentile(todas, 95):.2f} |\n")
    args.informe.parent.mkdir(parents=True, exist_ok=True)
    args.informe.write_text("".join(out), encoding="utf-8")
    print("".join(out))


if __name__ == "__main__":
    main()
