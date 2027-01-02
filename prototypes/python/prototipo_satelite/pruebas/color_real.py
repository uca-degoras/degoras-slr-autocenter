"""
PRUEBA - 585MC en las series reales, con el color del láser fijo y estimado en cada fotograma.

  python prototypes/python/prototipo_satelite/pruebas/color_real.py <PINF> <informe.md>

Series PNG y FIT, un proceso. No hay posición verdadera: dice cuánto publica cada variante, cuánto
se separan las dos cuando ambas publican y cuántas veces sirvió la estimación.
"""

from __future__ import annotations

import argparse
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import detecciones_reales as dr  # noqa: E402

s585 = dr.menu.s585


def medir(serie) -> list:
    fijo = s585.Detector585(s585.Config585(estimar_color=False))
    estimado = s585.Detector585()
    n = haz = usados = 0
    publica = [0, 0]
    colores, distancias = [], []
    for _, img in dr.fotogramas(serie):
        a, b = fijo.procesar(img), estimado.procesar(img)
        n += 1
        if b.haz_visto:
            haz += 1
            color = estimado.color_laser
            if color != estimado.cfg.color_laser:
                usados += 1
                colores.append(color)
        for i, r in enumerate((a, b)):
            publica[i] += r.estado == "siguiendo" and r.medida_nueva
        if all(r.estado == "siguiendo" and r.medida_nueva for r in (a, b)):
            distancias.append(math.dist((a.x, a.y), (b.x, b.y)))
    color = "-"
    if colores:
        m = np.median(np.array(colores), axis=0)
        color = f"{m[0]:.2f} / {m[1]:.2f}"
    dist = f"{np.median(distancias):.1f} ({max(distancias):.0f})" if distancias else "-"
    return ["/".join(serie["partes"]), n, haz, usados, color, publica[0], publica[1], dist]


def main() -> None:
    ap = argparse.ArgumentParser(description="Color del láser fijo frente a estimado, en la 585MC real.")
    ap.add_argument("pinf", type=Path)
    ap.add_argument("informe", type=Path)
    args = ap.parse_args()
    out = ["# 585MC en fotos reales: color del láser fijo y estimado\n\n",
           "| Serie | Fotogramas | Con haz | Estimación usada | R/G, B/G estimados | Publica, fijo | Publica, estimado "
           "| Distancia entre las dos, px: mediana (máx.) |\n|---|---|---|---|---|---|---|---|\n"]
    for serie in dr.buscar_series(args.pinf, args.pinf):
        if serie["cam"] != "Rx" or serie["tipo"] == "avi":
            continue
        fila = medir(serie)
        out.append(f"| `{fila[0]}` | " + " | ".join(map(str, fila[1:])) + " |\n")
        print(out[-1], end="", flush=True)
        args.informe.parent.mkdir(parents=True, exist_ok=True)
        args.informe.write_text("".join(out), encoding="utf-8")


if __name__ == "__main__":
    main()
