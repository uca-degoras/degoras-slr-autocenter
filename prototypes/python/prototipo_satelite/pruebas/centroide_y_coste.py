"""
PRUEBA - error de centroide por técnica y por cámara, detección de saturación y coste por
fotograma, sobre sintéticas.

  python prototypes/python/prototipo_satelite/pruebas/centroide_y_coste.py <informe.md> [--procesos 10]

El satélite está QUIETO (se mide el centroide, no el retraso de la mediana temporal) en una
posición subpíxel sorteada. Se cuentan los fotogramas confirmados a menos de la tolerancia.
El coste se mide después, en un solo proceso y con las imágenes ya en memoria.
"""

from __future__ import annotations

import argparse
import json
import math
import subprocess
import sys
import tempfile
import time
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bateria_sinteticas as bat  # noqa: E402
import satelite_orientado as so  # noqa: E402

menu, sat, s585 = bat.menu, bat.menu.sat, bat.menu.s585
FOTOGRAMAS, DESDE = 20, 8
SEMILLAS = (1, 2, 3)
# SNR: el último de cada cámara satura el satélite
PLAN = {"RASA": {"snr": (8, 10, 15, 20, 80), "tol": 3.0, "escala": 1.9325, "radio": 150,
                 "metodos": ("actual", "orientado")},
        "585MC": {"snr": (1, 2, 4, 8, 60), "tol": 15.0, "escala": 0.0758, "radio": 200,
                  "metodos": ("colores", "luminancia")}}
TECNICAS = ("cog", "ventana", "gauss", "publicado")


def generar(camara: str, haz: str, snr: float, semilla: int, carpeta: Path) -> None:
    c = PLAN[camara]
    rng = np.random.default_rng([semilla, int(snr * 10), bat.POSICIONES.index(haz)])
    r, a = c["radio"] * math.sqrt(rng.uniform()), rng.uniform(0, 2 * math.pi)
    cx, cy = menu.CAMARAS[camara]["sat"]
    x, y = cx + r * math.cos(a), cy + r * math.sin(a)
    orden = menu.argumentos_generador(camara, snr, haz, FOTOGRAMAS, semilla)
    orden += ["--satellite-pos", f"{x:.2f}", f"{y:.2f}", "--satellite-vel", "0", "0"]
    desplazamiento = menu.CAMARAS[camara]["haz"][haz]
    if desplazamiento:
        orden += ["--beam-tip", f"{x + desplazamiento[0]:.2f}", f"{y + desplazamiento[1]:.2f}"]
    subprocess.run([sys.executable, str(menu.GENERADOR), *orden, "--out-dir", str(carpeta)],
                   check=True, capture_output=True)


def ejecutar(camara: str, metodo: str, det, img):
    """Procesa un fotograma y devuelve (confirmado, resultado)."""
    if camara == "RASA":
        r = det.procesar(img)
    else:
        original = s585.buscar_haz
        if metodo == "luminancia":
            s585.buscar_haz = lambda rgb, campo, cfg: (campo & False, None)
        try:
            r = det.procesar(img)
        finally:
            s585.buscar_haz = original
    return r.estado == "siguiendo" and r.medida_nueva, r


def detector(camara: str, metodo: str):
    if camara == "585MC":
        return s585.Detector585()
    return (so.DetectorOrientado if metodo == "orientado" else sat.DetectorSatelite)(sat.Config(), [])


def una(tarea):
    camara, haz, snr, semilla, temporal = tarea
    c = PLAN[camara]
    carpeta = Path(temporal) / f"{camara}_{haz}_{snr}_{semilla}"
    generar(camara, haz, snr, semilla, carpeta)
    verdad = json.loads((carpeta / "ground_truth.json").read_text(encoding="utf-8"))["frames"]
    dets = {m: detector(camara, m) for m in c["metodos"]}
    filas = []
    for i, (_, img) in enumerate(menu.fotogramas_de(carpeta)):
        for metodo, det in dets.items():
            confirmado, r = ejecutar(camara, metodo, det, img)
            s = verdad[i].get("satellite")
            if i < DESDE or not confirmado or not s:
                continue
            real = (s["x"], s["y"])
            if math.dist((r.x, r.y), real) > c["tol"]:
                continue
            errores = {k: math.dist(v, real) for k, v in r.centroides.items()}
            errores["publicado"] = math.dist((r.x, r.y), real)
            filas.append((camara, metodo, haz, snr, errores, bool(r.saturado)))
    for f in carpeta.iterdir():
        f.unlink()
    return filas


def coste(temporal: str) -> list[str]:
    out = ["\n## Coste por fotograma (un proceso, sin lectura de disco)\n\n",
           "| Cámara | Método | Sin haz, ms | Con haz, ms |\n|---|---|---|---|\n"]
    for camara, c in PLAN.items():
        series = {}
        for haz in ("sin", "cerca"):
            carpeta = Path(temporal) / f"coste_{camara}_{haz}"
            generar(camara, haz, c["snr"][2], 1, carpeta)
            series[haz] = [img for _, img in menu.fotogramas_de(carpeta)]
        for metodo in c["metodos"]:
            celdas = []
            for haz in ("sin", "cerca"):
                det, ms = detector(camara, metodo), []
                for i, img in enumerate(series[haz]):
                    t = time.perf_counter()
                    ejecutar(camara, metodo, det, img)
                    if i >= DESDE:
                        ms.append((time.perf_counter() - t) * 1000)
                celdas.append(f"{np.median(ms):.0f}")
            out.append(f"| {camara} | `{metodo}` | {celdas[0]} | {celdas[1]} |\n")
    return out


def main() -> None:
    ap = argparse.ArgumentParser(description="Error de centroide, saturación y coste.")
    ap.add_argument("informe", type=Path)
    ap.add_argument("--procesos", type=int, default=10)
    args = ap.parse_args()
    args.informe.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temporal:
        tareas = [(cam, h, q, s, temporal) for cam, c in PLAN.items() for h in bat.POSICIONES
                  for q in c["snr"] for s in SEMILLAS]
        filas = []
        with ProcessPoolExecutor(args.procesos) as ex:
            for n, r in enumerate(ex.map(una, tareas), 1):
                filas += r
                if n % 10 == 0:
                    print(f"{n}/{len(tareas)}", flush=True)
        tabla_coste = coste(temporal)

    out = ["# Error de centroide, saturación y coste (sintéticas)\n\n",
           "Error en píxeles reales: mediana / percentil 95. `publicado` es el que entrega el detector "
           "(RASA: `ventana`, o `cog` si está saturado; 585MC: `cog`).\n"]
    for camara, c in PLAN.items():
        saturada = c["snr"][-1]
        out.append(f"\n## {camara} ({c['escala']}\"/px)\n\n| Método | Haz | Satélite | Fotogramas | "
                   + " | ".join(TECNICAS) + " |\n|" + "---|" * (len(TECNICAS) + 4) + "\n")
        for metodo in c["metodos"]:
            for haz in bat.POSICIONES:
                for satura in (False, True):
                    g = [f for f in filas if f[0] == camara and f[1] == metodo and f[2] == haz
                         and (f[3] == saturada) == satura]
                    celdas = []
                    for t in TECNICAS:
                        v = [f[4][t] for f in g if t in f[4]]
                        celdas.append(f"{np.median(v):.3f} / {np.percentile(v, 95):.3f}" if v else "-")
                    out.append(f"| `{metodo}` | {haz} | {'saturado' if satura else 'normal'} | {len(g)} | "
                               + " | ".join(celdas) + " |\n")
    out.append("\n## Detección de saturación\n\n| Cámara | Satélite | Fotogramas | Marcados como saturados |\n|---|---|---|---|\n")
    for camara, c in PLAN.items():
        for satura in (False, True):
            g = [f for f in filas if f[0] == camara and (f[3] == c["snr"][-1]) == satura]
            out.append(f"| {camara} | {'saturado' if satura else 'sin saturar'} | {len(g)} | {sum(f[5] for f in g)} |\n")
    args.informe.write_text("".join(out + tabla_coste), encoding="utf-8")
    print("".join(out + tabla_coste))


if __name__ == "__main__":
    main()
