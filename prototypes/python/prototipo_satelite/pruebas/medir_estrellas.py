"""Estrellas en las series PNG de la RASA, para calibrar las sintéticas.

Por serie, sobre los 4 fotogramas centrales: manchas que devuelve posiciones_brillantes (mediana) y, en el primero,
pico mediano sobre el fondo de las manchas de 6 a 2999 píxeles por encima de 5 sigmas.

Uso:
  python prototypes/python/prototipo_satelite/pruebas/medir_estrellas.py <carpeta PINF>/Celestron
"""

import argparse
import sys
from pathlib import Path

import numpy as np
from scipy import ndimage

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import satelite_estatico as sat


def medir(rutas: list[Path]) -> tuple[float, float]:
    cfg = sat.Config()
    medio = len(rutas) // 2
    imagenes = [sat.leer_png(p) for p in rutas[medio:medio + 4]]
    brillantes = float(np.median([len(sat.posiciones_brillantes(i, cfg)) for i in imagenes]))
    img = imagenes[0].astype(np.float32)
    muestra = img[::8, ::8]
    fondo = np.median(muestra)
    sigma = max(1.4826 * np.median(np.abs(muestra - fondo)), 1)
    etiquetas, n = ndimage.label(img > fondo + 5 * sigma, structure=np.ones((3, 3)))
    areas = np.bincount(etiquetas.ravel())[1:]
    validas = np.flatnonzero((areas >= 6) & (areas < 3000)) + 1
    if not len(validas):
        return brillantes, float("nan")
    picos = ndimage.maximum(img, etiquetas, validas) - fondo
    return brillantes, float(np.median(picos))


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("celestron", type=Path)
    args = ap.parse_args()
    print("| Serie | Manchas | Pico mediano sobre el fondo (ADU) |")
    print("|---|---|---|")
    for carpeta in sorted(p for p in args.celestron.glob("*/*") if p.is_dir()):
        rutas = sorted(p for p in carpeta.iterdir() if p.suffix.lower() == ".png")
        if len(rutas) < 4:
            continue
        brillantes, pico = medir(rutas)
        print(f"| {carpeta.parent.name} {carpeta.name} | {brillantes:.0f} | {pico:.0f} |", flush=True)


if __name__ == "__main__":
    main()
