"""
PRUEBA (prototipo en Python) - Issue #27.

Evalúa satelite_estatico.py contra el ground_truth.json de generar_sinteticas.py.

  python prototypes/python/prototipo_satelite/evaluar_sinteticas.py data/sinteticas_6248
  python prototypes/python/prototipo_satelite/evaluar_sinteticas.py data/sinteticas_6248/02_... --detalle
"""

from __future__ import annotations

import argparse
import json
import math
from pathlib import Path

import numpy as np

from satelite_estatico import DetectorSatelite, leer_png


def evaluar(serie: Path, tolerancia: float, detalle: bool) -> None:
    verdad = json.loads((serie / "ground_truth.json").read_text(encoding="utf-8"))["frames"]
    det = DetectorSatelite()
    aciertos = falsos = esperados = haz_bien = medidos = 0
    errores, tiempos = [], []
    for i, v in enumerate(verdad):
        r = det.procesar(leer_png(serie / v["file"]), v["file"])
        sat = v["satellite"]
        error = math.dist((r.x, r.y), (sat["x"], sat["y"])) if r.x is not None and sat else None
        if detalle:
            print(f"    f{i:02d} {r.estado:11s} error={'-' if error is None else f'{error:.2f}'} "
                  f"haz={r.haz_visto} (verdad {v['laser_beam'] is not None})")
        # La primera confirmación posible es el fotograma 4 (3 para la mediana + 3 detecciones).
        if i < 4:
            continue
        medidos += 1
        tiempos.append(sum(r.tiempos_ms.values()))
        confirmado = r.estado == "siguiendo" and r.medida_nueva
        bien = confirmado and error is not None and error <= tolerancia
        esperados += sat is not None
        aciertos += bien
        falsos += confirmado and not bien
        if bien:
            errores.append(error)
        # El haz "está" en la mediana si aparece en 3 o más de los últimos 5 fotogramas.
        haz_bien += r.haz_visto == (sum(f["laser_beam"] is not None for f in verdad[max(0, i - 4):i + 1]) >= 3)
    err = f"{np.median(errores):.2f}" if errores else "-"
    print(f"{serie.name:38s} aciertos {aciertos:2d}/{esperados:<2d}  falsos {falsos:2d}/{medidos:<2d}  "
          f"error mediano {err:>5s} px  haz {haz_bien}/{medidos}  {np.median(tiempos):.0f} ms")


def main() -> None:
    ap = argparse.ArgumentParser(description="Evalúa el detector contra ground_truth.json.")
    ap.add_argument("carpeta", type=Path, help="una serie o una carpeta con series")
    ap.add_argument("--tolerancia", type=float, default=3.0, help="error máximo de un acierto, en px")
    ap.add_argument("--detalle", action="store_true", help="una línea por fotograma")
    args = ap.parse_args()
    series = sorted(p.parent for p in args.carpeta.rglob("ground_truth.json"))
    if not series:
        ap.error("no hay ningún ground_truth.json en esa carpeta")
    for serie in series:
        evaluar(serie, args.tolerancia, args.detalle)


if __name__ == "__main__":
    main()
