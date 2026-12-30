"""
PRUEBA - temblor del centroide en las series reales de la RASA, midiendo sobre la mediana
temporal o sobre el fotograma actual (Config.centroide). La detección es la de DetectorOrientado.

  python prototypes/python/prototipo_satelite/pruebas/temblor_centroide.py <PINF> <informe.md> [--procesos 8]

No hay posición verdadera. Se usan solo los fotogramas en que las DOS variantes publican medida.
  paso          distancia entre posiciones de fotogramas seguidos (incluye el movimiento real)
  2.ª dif. p=1  |a - 2b + c| / raíz(6) de tres fotogramas seguidos: quita el movimiento uniforme
                y estima el ruido por eje. La mediana comparte fotogramas entre posiciones
                seguidas, así que aquí sale favorecida
  2.ª dif. p=5  lo mismo con fotogramas separados 5 (la ventana de la mediana): medidas
                independientes en las dos variantes
Solo series PNG y FIT. Se descartan los tramos con un salto de más de 10 px (cambio de objeto).
"""

from __future__ import annotations

import argparse
import math
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import detecciones_reales as dr  # noqa: E402

sat = dr.menu.sat
so = dr.menu.so
VARIANTES = ("mediana", "actual")
SALTO = 10.0


def medir(tarea):
    serie, mapa = tarea
    calientes = dr.menu.leer_calientes(mapa)
    dets = {v: so.DetectorOrientado(sat.Config(centroide=v), calientes) for v in VARIANTES}
    pos = {v: {} for v in VARIANTES}
    for i, (_, img) in enumerate(dr.fotogramas(serie)):
        for v, det in dets.items():
            r = det.procesar(img)
            if r.estado == "siguiendo" and r.medida_nueva:
                pos[v][i] = (r.x, r.y)
    comunes = sorted(set(pos["mediana"]) & set(pos["actual"]))
    res = {}
    for v in VARIANTES:
        p = {i: np.array(pos[v][i]) for i in comunes}
        paso = [math.dist(p[i - 1], p[i]) for i in p
                if i - 1 in p and math.dist(p[i - 1], p[i]) <= SALTO]
        res[v] = {"paso": paso}
        for k in (1, 5):
            res[v][f"dif{k}"] = [float(np.linalg.norm(p[i - k] - 2 * p[i] + p[i + k]) / math.sqrt(6))
                                 for i in p if i - k in p and i + k in p
                                 and math.dist(p[i - k], p[i]) <= SALTO * k
                                 and math.dist(p[i], p[i + k]) <= SALTO * k]
    return "/".join(serie["partes"]), len(comunes), res


def celda(v: list) -> str:
    if not v:
        return "-"
    return f"{np.median(v):.2f} ({np.percentile(v, 95):.2f})".replace(".", ",")


def main() -> None:
    ap = argparse.ArgumentParser(description="Temblor del centroide en series reales de la RASA.")
    ap.add_argument("pinf", type=Path)
    ap.add_argument("informe", type=Path)
    ap.add_argument("--procesos", type=int, default=8)
    ap.add_argument("--calientes", type=Path, default=dr.menu.CALIENTES)
    args = ap.parse_args()
    series = [s for s in dr.buscar_series(args.pinf, args.pinf)
              if s["cam"] == "Celestron" and s["tipo"] != "avi"]
    with ProcessPoolExecutor(args.procesos) as ex:
        filas = sorted(ex.map(medir, [(s, args.calientes) for s in series]))

    columnas = [("paso", "Paso"), ("dif1", "2.ª dif. p=1"), ("dif5", "2.ª dif. p=5")]
    cabecera = [f"{n}, {v}" for _, n in columnas for v in VARIANTES]
    out = ["# Temblor del centroide en series reales de la RASA\n\n",
           "Píxeles: mediana (percentil 95).\n\n",
           "| Serie | Medidas comunes | " + " | ".join(cabecera) + " |\n",
           "|" + "---|" * (len(cabecera) + 2) + "\n"]
    usadas = [f for f in filas if f[1] >= 10]
    for nombre, n, res in usadas:
        out.append(f"| `{nombre}` | {n} | "
                   + " | ".join(celda(res[v][c]) for c, _ in columnas for v in VARIANTES) + " |\n")
    total = {v: {c: [x for _, _, r in usadas for x in r[v][c]] for c, _ in columnas} for v in VARIANTES}
    out.append(f"| **Todas** | {sum(n for _, n, _ in usadas)} | "
               + " | ".join(celda(total[v][c]) for c, _ in columnas for v in VARIANTES) + " |\n")
    out.append("\n")
    for c, n in columnas:  # series con al menos 5 valores: en cuántas tiembla menos cada variante
        pares = [(np.median(r["mediana"][c]), np.median(r["actual"][c])) for _, _, r in usadas
                 if len(r["mediana"][c]) >= 5]
        out.append(f"- {n}: `mediana` menor en {sum(m < a for m, a in pares)} series, `actual` menor en "
                   f"{sum(a < m for m, a in pares)}, de {len(pares)}.\n")
    out.append(f"\n{len(series)} series PNG o FIT; {len(series) - len(usadas)} con menos de 10 medidas comunes "
               "no figuran.\n")
    args.informe.parent.mkdir(parents=True, exist_ok=True)
    args.informe.write_text("".join(out), encoding="utf-8")
    print("".join(out))


if __name__ == "__main__":
    main()
