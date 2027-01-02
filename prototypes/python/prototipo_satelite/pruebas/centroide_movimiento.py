"""
PRUEBA - retraso y error del centroide según dónde se mide, con el satélite quieto y en
movimiento, sobre sintéticas.

  python prototypes/python/prototipo_satelite/pruebas/centroide_movimiento.py <informe.md> [--procesos 8]

Variantes (la detección va siempre sobre la mediana temporal):
  mediana  centroide sobre la mediana
  actual   fotograma actual, restando el fondo espacial (RASA: tras suprimir el haz)
  resta    fotograma actual menos la mediana de los anteriores
El error se mide contra la posición verdadera del fotograma actual y contra la de hace k
fotogramas (2 en la RASA, 1 en la 585MC: el retraso de su mediana).
"""

from __future__ import annotations

import argparse
import json
import math
import subprocess
import sys
import tempfile
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import centroide_y_coste as cyc  # noqa: E402

bat, menu, sat, so, s585 = cyc.bat, cyc.menu, cyc.sat, cyc.so, cyc.s585
FOTOGRAMAS, DESDE = 20, 8
SEMILLAS = (1, 2, 3)
VARIANTES = ("mediana", "actual", "resta")
TECNICAS = ("cog", "ventana", "gauss")
# El último SNR de cada cámara satura el satélite. vel en px/fotograma.
PLAN = {"RASA": {"snr": (8, 15, 80), "tol": 8.0, "k": 2, "radio": 150,
                 "vel": ((0, 0), (0.1, -0.05), (0.4, -0.2), (1.0, -0.5))},
        "585MC": {"snr": (4, 60), "tol": 40.0, "k": 1, "radio": 200,
                  "vel": ((0, 0), (2, -1), (6, -3))}}


def generar(camara, haz, snr, vel, semilla, carpeta: Path) -> None:
    c = PLAN[camara]
    rng = np.random.default_rng([semilla, int(snr * 10), bat.POSICIONES.index(haz)])
    r, a = c["radio"] * math.sqrt(rng.uniform()), rng.uniform(0, 2 * math.pi)
    cx, cy = menu.CAMARAS[camara]["sat"]
    x, y = cx + r * math.cos(a), cy + r * math.sin(a)
    orden = menu.argumentos_generador(camara, snr, haz, FOTOGRAMAS, semilla)
    orden += ["--satellite-pos", f"{x:.2f}", f"{y:.2f}", "--satellite-vel", str(vel[0]), str(vel[1])]
    desplazamiento = menu.CAMARAS[camara]["haz"][haz]
    if desplazamiento:  # el haz se coloca respecto a la posición a mitad de serie
        mx, my = x + vel[0] * FOTOGRAMAS / 2, y + vel[1] * FOTOGRAMAS / 2
        orden += ["--beam-tip", f"{mx + desplazamiento[0]:.2f}", f"{my + desplazamiento[1]:.2f}"]
    subprocess.run([sys.executable, str(menu.GENERADOR), *orden, "--out-dir", str(carpeta)],
                   check=True, capture_output=True)


def detector(camara: str, variante: str):
    if camara == "585MC":
        return s585.Detector585(s585.Config585(centroide=variante))
    return so.DetectorOrientado(sat.Config(centroide=variante), [])


def una(tarea):
    camara, haz, snr, vel, semilla, temporal = tarea
    c = PLAN[camara]
    carpeta = Path(temporal) / f"{camara}_{haz}_{snr}_{vel[0]}_{semilla}"
    generar(camara, haz, snr, vel, semilla, carpeta)
    verdad = [f.get("satellite") for f in
              json.loads((carpeta / "ground_truth.json").read_text(encoding="utf-8"))["frames"]]
    dets = {v: detector(camara, v) for v in VARIANTES}
    filas = []
    for i, (_, img) in enumerate(menu.fotogramas_de(carpeta)):
        for variante, det in dets.items():
            r = det.procesar(img)
            if i < DESDE or r.estado != "siguiendo":
                continue
            real, antes = verdad[i], verdad[i - c["k"]]
            dudoso = any(a.startswith("centroide_dudoso") for a in r.avisos)
            if not r.medida_nueva:
                if dudoso:
                    filas.append((camara, variante, haz, snr, vel[0], None, None))
                continue
            if math.dist((r.x, r.y), (real["x"], real["y"])) > c["tol"]:
                continue
            pos = dict(r.centroides, publicado=(r.x, r.y))
            filas.append((camara, variante, haz, snr, vel[0],
                          {t: math.dist(p, (real["x"], real["y"])) for t, p in pos.items()},
                          {t: math.dist(p, (antes["x"], antes["y"])) for t, p in pos.items()}))
    for f in carpeta.iterdir():
        f.unlink()
    carpeta.rmdir()
    return filas


def celda(filas, indice, tecnica):
    v = [f[indice][tecnica] for f in filas if f[indice] is not None]
    return f"{np.median(v):.2f} / {np.percentile(v, 95):.2f}" if v else "-"


def informe(filas) -> str:
    out = ["# Centroide: retraso y error según dónde se mide (sintéticas)\n\n",
           "Píxeles reales, mediana / percentil 95. `n` son medidas publicadas; `dudosas`, fotogramas confirmados "
           "en los que no se publicó medida. `publicado` es lo que entrega el detector.\n"]
    for camara, c in PLAN.items():
        saturada = c["snr"][-1]
        for satura in (False, True):
            titulo = "saturado" if satura else "sin saturar"
            out.append(f"\n## {camara}, satélite {titulo}\n\n| Vel. x (px/fot) | Variante | n | dudosas | "
                       + " | ".join(f"{t} (actual)" for t in TECNICAS + ("publicado",))
                       + f" | publicado (hace {c['k']}) |\n|" + "---|" * 9 + "\n")
            for vel in c["vel"]:
                for variante in VARIANTES:
                    g = [f for f in filas if f[0] == camara and f[1] == variante and f[4] == vel[0]
                         and (f[3] == saturada) == satura]
                    out.append(f"| {vel[0]:g} | `{variante}` | {sum(f[5] is not None for f in g)} | "
                               f"{sum(f[5] is None for f in g)} | "
                               + " | ".join(celda(g, 5, t) for t in TECNICAS + ("publicado",))
                               + f" | {celda(g, 6, 'publicado')} |\n")
        out.append(f"\n## {camara}, por posición del haz (sin saturar, en movimiento, error contra el actual)\n\n"
                   "| Haz | Variante | n | " + " | ".join(TECNICAS) + " |\n|" + "---|" * 6 + "\n")
        for haz in bat.POSICIONES:
            for variante in VARIANTES:
                g = [f for f in filas if f[0] == camara and f[1] == variante and f[2] == haz and f[3] != saturada
                     and f[4] != 0 and f[5] is not None]
                out.append(f"| {haz} | `{variante}` | {len(g)} | " + " | ".join(celda(g, 5, t) for t in TECNICAS) + " |\n")
    return "".join(out)


def main() -> None:
    ap = argparse.ArgumentParser(description="Retraso y error del centroide.")
    ap.add_argument("informe", type=Path)
    ap.add_argument("--procesos", type=int, default=8)
    args = ap.parse_args()
    args.informe.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temporal:
        tareas = [(cam, h, q, v, s, temporal) for cam, c in PLAN.items() for h in bat.POSICIONES
                  for q in c["snr"] for v in c["vel"] for s in SEMILLAS]
        filas = []
        with ProcessPoolExecutor(args.procesos) as ex:
            for n, r in enumerate(ex.map(una, tareas), 1):
                filas += r
                if n % 20 == 0:
                    print(f"{n}/{len(tareas)}", flush=True)
    texto = informe(filas)
    args.informe.write_text(texto, encoding="utf-8")
    print(texto)


if __name__ == "__main__":
    main()
