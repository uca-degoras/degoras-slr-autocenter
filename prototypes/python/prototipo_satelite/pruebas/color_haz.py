"""
PRUEBA - color del haz láser (R/G y B/G) en las series reales de la 585MC.

  python prototypes/python/prototipo_satelite/pruebas/color_haz.py <PINF> <informe.md> [--procesos 3]

En hasta 10 fotogramas por serie PNG o FIT: se quita a cada color su fondo (un anillo
alrededor del haz, dentro del diafragma de campo), se toma por haz la mayor región verde, grande y alargada, y
en sus píxeles sin saturar se calculan R/G y B/G como cociente de medias recortadas. Se descarta la región
si R o B pasan del 60 % del verde: no es el láser.
"""

from __future__ import annotations

import argparse
import math
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
from scipy import ndimage

sys.path.insert(0, str(Path(__file__).resolve().parent))
import detecciones_reales as dr  # noqa: E402

s585 = dr.menu.s585
MINIMO_VERDE = 8.0    # niveles sobre el fondo para contar un píxel como haz
AREA_MINIMA = 2400    # píxeles a media resolución


def recortada(v: np.ndarray) -> float:
    """Media sin el 1 % de cada extremo (estrellas y píxeles calientes)."""
    lo, hi = np.percentile(v, (1, 99))
    return float(v[(v >= lo) & (v <= hi)].mean())


def medir_fotograma(img: np.ndarray, cfg) -> tuple[float, float, float] | None:
    r = img[0::2, 0::2].astype(np.float32)
    g = (img[0::2, 1::2].astype(np.float32) + img[1::2, 0::2]) / 2
    b = img[1::2, 1::2].astype(np.float32)
    campo = s585.mascara_campo(g.shape, cfg)
    suave = ndimage.gaussian_filter(g, 3)
    etiquetas, n = ndimage.label((suave - np.median(suave[campo]) > MINIMO_VERDE) & campo)
    if n == 0:
        return None
    areas = np.bincount(etiquetas.ravel())
    areas[0] = 0
    mayor = etiquetas == areas.argmax()
    if areas.max() < AREA_MINIMA:
        return None
    ys, xs = np.nonzero(mayor)
    ejes = np.linalg.eigvalsh(np.cov(np.stack([xs, ys])))
    if math.sqrt(ejes[1] / max(ejes[0], 1e-6)) < 1.4:  # no es alargada: no es un haz
        return None
    # Fondo local, en un anillo alrededor del haz: en las reales el cielo no es uniforme (sobre todo en azul).
    cerca = ndimage.distance_transform_edt(~mayor)
    fuera = campo & (cerca > 15) & (cerca <= 75)
    validos = mayor & (r < 250) & (g < 250) & (b < 250)
    if validos.sum() < AREA_MINIMA // 2 or not fuera.any():
        return None
    # Medias, no medianas: con 8 bits y pocos niveles de señal la mediana salta de unidad en unidad.
    nivel = [float(recortada(c[validos]) - recortada(c[fuera])) for c in (r, g, b)]
    if nivel[1] < MINIMO_VERDE:
        return None
    if max(nivel[0], nivel[2]) > 0.6 * nivel[1]:  # no es verde: luz blanca (luna, cielo, estrella)
        return None
    return nivel[0] / nivel[1], nivel[2] / nivel[1], nivel[1]


def medir(serie):
    cfg = s585.Config585()
    rutas = serie["rutas"]
    paso = max(1, len(rutas) // 10)
    corta = dict(serie, rutas=rutas[::paso][:10])
    valores = [v for _, img in dr.fotogramas(corta) if (v := medir_fotograma(img, cfg))]
    return "/".join(serie["partes"]), len(valores), np.median(valores, axis=0) if valores else None


def main() -> None:
    ap = argparse.ArgumentParser(description="Color del haz en las series reales de la 585MC.")
    ap.add_argument("pinf", type=Path)
    ap.add_argument("informe", type=Path)
    ap.add_argument("--procesos", type=int, default=3)
    args = ap.parse_args()
    series = [s for s in dr.buscar_series(args.pinf, args.pinf) if s["cam"] == "Rx" and s["tipo"] != "avi"]
    with ProcessPoolExecutor(args.procesos) as ex:
        filas = sorted(ex.map(medir, series), key=lambda f: f[0])
    con = [f for f in filas if f[1]]
    out = ["# Color del haz en las series reales de la 585MC\n\n",
           "| Serie | Fotogramas con haz | R/G | B/G | Verde sobre el fondo |\n|---|---|---|---|---|\n"]
    out += [f"| `{n}` | {k} | {v[0]:.3f} | {v[1]:.3f} | {v[2]:.0f} |\n" for n, k, v in con]
    if con:
        todo = np.array([v for _, _, v in con])
        q = np.percentile(todo, [25, 50, 75], axis=0)
        out.append(f"\n{len(con)} de {len(series)} series con haz. Mediana entre series (cuartiles): "
                   f"R/G = {q[1][0]:.3f} ({q[0][0]:.3f} a {q[2][0]:.3f}), "
                   f"B/G = {q[1][1]:.3f} ({q[0][1]:.3f} a {q[2][1]:.3f}).\n")
    args.informe.parent.mkdir(parents=True, exist_ok=True)
    args.informe.write_text("".join(out), encoding="utf-8")
    print("".join(out))


if __name__ == "__main__":
    main()
