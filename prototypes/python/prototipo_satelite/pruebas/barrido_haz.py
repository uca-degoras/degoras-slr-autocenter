"""
PRUEBA - cómo quitar el haz en la RASA: variantes, umbral K_HAZ y comparación con el método
anterior, sobre sintéticas con el satélite en la punta, dentro, cerca y lejos del haz.

  python prototypes/python/prototipo_satelite/pruebas/barrido_haz.py <salida.jsonl> --semillas 21 22 23
  python .../barrido_haz.py <salida.jsonl> --semillas 31 32 33 --modo final

Modo 'variantes' (elegir): nada, resta (mediana a lo largo del haz, el método anterior) y
top-hat con distintos segmentos, cada uno con K_HAZ 5, 7 y 9.
Modo 'final' (puntuar): 'anterior' frente a DetectorOrientado tal como queda.
El haz va fijo (--laser-snr 8, 20, 40 y 75); con 40 o más satura su punta y un satélite situado
ahí no se ve. Se puntúan los fotogramas 8 a 15, acierto a 3 px. Si el fichero ya tiene series,
continúa por las que faltan.
"""

from __future__ import annotations

import argparse
import json
import math
import shutil
import subprocess
import sys
import tempfile
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path

import numpy as np
from scipy import ndimage

sys.path.insert(0, str(Path(__file__).resolve().parent))
import menu_satelites as menu  # noqa: E402
import satelite_orientado as so  # noqa: E402

sat = menu.sat
HAZ = {"punta": (0, 0), "dentro": (0, -150), "cerca": (10, 45), "lejos": (640, 45), "sin": None}
SNRS = (0, 8, 10, 15, 30)
LASER = (8, 20, 40, 75)
N, DESDE = 16, 8


# ------------------------------------------------------------------ método anterior

def mascara_anterior(img):
    """Como so.mascara_haz sin exigir que la región sea alargada."""
    media = ndimage.gaussian_filter(img[::2, ::2], 4)
    etiquetas, _ = ndimage.label(media > np.percentile(media, 10) + 3.0)
    areas = np.bincount(etiquetas.ravel())
    areas[0] = 0
    haz = ndimage.binary_dilation((areas >= so.AREA_HAZ // 4)[etiquetas], iterations=5)
    return np.repeat(np.repeat(haz, 2, 0), 2, 1)[:img.shape[0], :img.shape[1]]


def resta(img, haz):
    """Resta la mediana de muestras tomadas a lo largo del eje del haz."""
    if haz.sum() < so.AREA_HAZ:
        return img
    ys, xs = np.nonzero(haz)
    ux, uy = so.eje_de(ys[::7], xs[::7])
    pasos = [t for t in range(-33, 34, 4) if abs(t) >= 5]
    a_lo_largo = np.median(np.stack([ndimage.shift(img, (t * uy, t * ux), order=1, mode="nearest")
                                     for t in pasos]), axis=0)
    cielo = float(np.median(img[::4, ::4]))
    ruido = np.sqrt((np.maximum(a_lo_largo, cielo) + 6.25) / (cielo + 6.25))
    return np.where(haz, (img - a_lo_largo) / ruido + cielo, img).astype(np.float32)


def top_hat(img, haz, largo, abanico):
    if haz.sum() < so.AREA_HAZ:
        return img
    antes = so.LARGO_SEGMENTO, so.ABANICO
    so.LARGO_SEGMENTO, so.ABANICO = largo, abanico
    try:
        return so.quitar_haz(img, haz)
    finally:
        so.LARGO_SEGMENTO, so.ABANICO = antes


FILTROS = {"nada": lambda im, haz: im, "resta": resta}
for _l in (9, 15, 25):
    FILTROS[f"th{_l}"] = lambda im, haz, l=_l: top_hat(im, haz, l, (0.0,))
    FILTROS[f"th{_l}ab"] = lambda im, haz, l=_l: top_hat(im, haz, l, so.ABANICO)


def con_filtro(filtro, mascara, k):
    def detectar(img, cfg, x0=0, y0=0, fondo=None):
        img = img.astype(np.float32)
        haz = mascara(img)
        manchas = sat.detectar(filtro(img, haz), cfg, x0, y0, None)
        return so.quitar_manchas_flojas(img, manchas, x0, y0, k, haz)
    return detectar


def detectores(modo):
    antes = sat.Config(centroide="mediana")  # el método anterior medía sobre la mediana
    if modo == "final":
        return {"anterior|7": sat.DetectorSatelite(antes, [], con_filtro(resta, mascara_anterior, 7.0),
                                                   so.posiciones_sin_haz),
                "final|7": so.DetectorOrientado(sat.Config(), [])}
    return {f"{n}|{k:g}": sat.DetectorSatelite(antes, [], con_filtro(f, so.mascara_haz, k),
                                              so.posiciones_sin_haz)
            for n, f in FILTROS.items() for k in (5.0, 7.0, 9.0)}


# ------------------------------------------------------------------ series

def generar(haz, snr, laser, semilla, carpeta):
    rng = np.random.default_rng([semilla, snr, laser, list(HAZ).index(haz)])
    r, a = 150 * math.sqrt(rng.uniform()), rng.uniform(0, 2 * math.pi)
    x, y = 3060 + r * math.cos(a), 2110 + r * math.sin(a)
    orden = menu.argumentos_generador("RASA", snr, "sin", N, semilla)
    orden += ["--satellite-pos", f"{x:.1f}", f"{y:.1f}"]
    d = HAZ[haz]
    if d is not None:  # en 'dentro' la punta queda 150 px por encima del satélite
        orden += ["--laser-beam", "--beam-style", "cone", "--beam-angle", "90", "--laser-snr", str(laser),
                  "--beam-tip", f"{x + d[0]:.1f}", f"{y + d[1]:.1f}"]
    subprocess.run([sys.executable, str(menu.GENERADOR), *orden, "--out-dir", str(carpeta)], check=True,
                   capture_output=True)


def una(tarea):
    modo, haz, snr, laser, semilla, temporal = tarea
    carpeta = Path(temporal) / f"{haz}_{snr}_{laser}_{semilla}"
    generar(haz, snr, laser, semilla, carpeta)
    verdad = json.loads((carpeta / "ground_truth.json").read_text(encoding="utf-8"))["frames"]
    dets = detectores(modo)
    cuenta = {k: {"VP": 0, "VN": 0, "FP": 0, "FN": 0, "err": []} for k in dets}
    for i, (_, img) in enumerate(menu.fotogramas_de(carpeta)):
        s = verdad[i].get("satellite")
        for k, det in dets.items():
            res = det.procesar(img)
            if i < DESDE:
                continue
            c = cuenta[k]
            if res.estado == "siguiendo" and res.medida_nueva:
                e = math.dist((res.x, res.y), (s["x"], s["y"])) if s else None
                if e is not None and e <= 3:
                    c["VP"] += 1
                    c["err"].append(round(e, 3))
                else:
                    c["FP"] += 1
            else:
                c["FN" if s else "VN"] += 1
    shutil.rmtree(carpeta)
    return {"haz": haz, "snr": snr, "laser": laser, "semilla": semilla, "cuenta": cuenta}


def resumen(filas) -> str:
    def suma(k, cond):
        t, err = defaultdict(int), []
        for f in filas:
            if cond(f):
                for g in ("VP", "VN", "FP", "FN"):
                    t[g] += f["cuenta"][k][g]
                err += f["cuenta"][k]["err"]
        return t, err

    def pct(a, b):
        return f"{100 * a / b:.1f}" if b else "-"

    out = [f"{len(filas)} series\n\n| Método y K_HAZ | Detección % | Falsas % | Falsas sin satélite % | Error, px |\n"
           "|---|---|---|---|---|\n"]
    for k in filas[0]["cuenta"]:
        t, e = suma(k, lambda f: True)
        sin = suma(k, lambda f: f["snr"] == 0)[0]
        out.append(f"| `{k}` | {pct(t['VP'], t['VP'] + t['FN'])} | {pct(t['FP'], sum(t.values()))} | "
                   f"{pct(sin['FP'], sum(sin.values()))} | {np.median(e) if e else float('nan'):.2f} |\n")
    out.append("\nDetección % / falsas %, con K_HAZ = 7, por posición del haz y --laser-snr:\n\n| Método | Haz | "
               + " | ".join(map(str, LASER)) + " |\n|" + "---|" * (len(LASER) + 2) + "\n")
    for k in filas[0]["cuenta"]:
        if not k.endswith("|7"):
            continue
        for haz in HAZ:
            celdas = []
            for laser in LASER:
                t = suma(k, lambda f: f["haz"] == haz and f["laser"] == laser)[0]
                celdas.append(f"{pct(t['VP'], t['VP'] + t['FN'])} / {pct(t['FP'], sum(t.values()))}"
                              if sum(t.values()) else "-")
            out.append(f"| `{k}` | {haz} | " + " | ".join(celdas) + " |\n")
    return "".join(out)


def main() -> None:
    ap = argparse.ArgumentParser(description="Variantes para quitar el haz y su comparación.")
    ap.add_argument("salida", type=Path)
    ap.add_argument("--semillas", type=int, nargs="+", default=[31, 32, 33])
    ap.add_argument("--modo", choices=("variantes", "final"), default="variantes")
    ap.add_argument("--procesos", type=int, default=8)
    args = ap.parse_args()
    args.salida.parent.mkdir(parents=True, exist_ok=True)
    filas = []
    if args.salida.exists():
        filas = [json.loads(t) for t in args.salida.read_text(encoding="utf-8").splitlines()]
    hechas = {(f["haz"], f["snr"], f["laser"], f["semilla"]) for f in filas}
    with tempfile.TemporaryDirectory() as temporal, ProcessPoolExecutor(args.procesos) as ex, \
            args.salida.open("a", encoding="utf-8") as f:
        tareas = [(args.modo, h, q, l, s, temporal) for s in args.semillas for h in HAZ for q in SNRS
                  for l in (LASER if h != "sin" else LASER[:1]) if (h, q, l, s) not in hechas]
        futuros = [ex.submit(una, t) for t in tareas]
        for n, futuro in enumerate(as_completed(futuros), 1):
            filas.append(futuro.result())
            f.write(json.dumps(filas[-1]) + "\n")
            f.flush()
            if n % 20 == 0:
                print(f"{n}/{len(tareas)}", flush=True)
    texto = resumen(filas)
    args.salida.with_suffix(".md").write_text(texto, encoding="utf-8")
    print(texto)


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    main()
