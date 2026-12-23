"""
PRUEBA (prototipo en Python, no es código del producto) - Issue #27 / Plan #14.
Registro: docs/experimentos/2026-12-22_deteccion_satelite.md

visualizador_satelite.py

Visor interactivo fotograma a fotograma para depurar la detección del satélite:
  - Izquierda: señal sobre el fondo (img_proc - mapa_bg) para ver qué entra en el umbral.
  - Derecha:   imagen procesada con estrellas (cian), láser descartado (naranja),
               satélite clasificado (verde lima) y verdad terreno (cruz verde discontinua).

Requisitos: numpy, pillow, matplotlib
Uso (desde la raíz del repositorio):
  python prototypes/python/prototipo_satelite/visualizador_satelite.py --dir data/porculeras/01_rasa_tenue_campo_denso_laser
"""

from __future__ import annotations

import argparse
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np
from matplotlib.widgets import Slider

from prototypes.python.prototipo_satelite.cacota.deteccion_satelite import (
    PARAMETROS_DEFECTO,
    bayer_sum_2x2,
    binning_nxn,
    calcular_mascara_diafragma,
    cargar_secuencia,
    coord_asociacion,
    ejecutar_pipeline_secuencia,
    fondo_global_robusto,
    fondo_rejilla_celdas,
    leer_png_crudo,
    suavizar_gaussiano,
)


def _imagen_panel_izq(ruta_png: Path, camara: str, params: dict) -> tuple[np.ndarray, float]:
    raw = leer_png_crudo(ruta_png)
    factor = 1.0
    if camara == "585MC":
        img = bayer_sum_2x2(raw)
        factor = 2.0
    else:
        img = raw.astype(np.float32)

    if params["binning"] > 1:
        img = binning_nxn(img, params["binning"])
        factor *= params["binning"]

    mascara = calcular_mascara_diafragma(img) if camara == "585MC" else None
    if params["metodo_fondo"] == "global":
        mapa_bg, _ = fondo_global_robusto(img, mascara=mascara)
    else:
        mapa_bg, _ = fondo_rejilla_celdas(img, tam_celda=128, mascara=mascara)

    img_det = suavizar_gaussiano(img, params["suavizado"]) if params["suavizado"] > 0 else img
    return np.clip(img_det - mapa_bg, 0.0, None), factor


def ejecutar_visualizador(carpeta: Path, camara_forzada: str | None, params: dict) -> None:
    rutas_png, gt = cargar_secuencia(carpeta)
    if not rutas_png:
        raise FileNotFoundError(f"No hay PNGs en {carpeta}")

    camara = camara_forzada or (gt["camera"] if gt else "RASA")
    resultados = ejecutar_pipeline_secuencia(rutas_png, camara=camara, **params)
    frames_gt = {f["file"]: f for f in gt.get("frames", [])} if gt else {}

    fig = plt.figure(figsize=(14, 7.5))
    ax_sig = fig.add_axes([0.04, 0.18, 0.43, 0.72])
    ax_det = fig.add_axes([0.52, 0.18, 0.43, 0.72])
    ax_slider = fig.add_axes([0.15, 0.06, 0.70, 0.04])
    slider = Slider(ax_slider, "Fotograma", 0, len(rutas_png) - 1, valinit=0, valstep=1)

    def dibujar(idx: int) -> None:
        idx = int(idx)
        res = resultados[idx]
        ruta = rutas_png[idx]
        senal, factor = _imagen_panel_izq(ruta, camara, params)
        vmax = max(10.0, float(np.percentile(senal, 99.7)))

        ax_sig.clear()
        ax_sig.imshow(senal, cmap="gray", vmin=0, vmax=vmax)
        ax_sig.set_title(f"Señal - Fondo ({camara})")
        ax_sig.axis("off")

        raw = leer_png_crudo(ruta)
        ax_det.clear()
        ax_det.imshow(raw, cmap="gray", vmin=0, vmax=max(30.0, float(np.percentile(raw, 99.8))))

        est_x, est_y = [], []
        las_x, las_y = [], []
        sat_x, sat_y = [], []
        for c in res.candidatos:
            cx, cy = coord_asociacion(c)
            if c.es_laser or c.clase == "laser":
                las_x.append(cx)
                las_y.append(cy)
            elif c.clase == "satelite":
                sat_x.append(cx)
                sat_y.append(cy)
            else:
                est_x.append(cx)
                est_y.append(cy)

        if est_x:
            ax_det.scatter(est_x, est_y, s=35, facecolors="none", edgecolors="cyan", label=f"Estrellas ({len(est_x)})")
        if las_x:
            ax_det.scatter(las_x, las_y, s=60, marker="x", c="orange", label=f"Láser ({len(las_x)})")
        if sat_x:
            ax_det.scatter(sat_x, sat_y, s=130, facecolors="none", edgecolors="lime", linewidths=2, label="Satélite pred")

        f_gt = frames_gt.get(res.archivo)
        if f_gt and f_gt.get("satellite") is not None:
            sg = f_gt["satellite"]
            ax_det.scatter(sg["x"], sg["y"], s=140, marker="+", c="red", linewidths=2, label="Satélite GT")

        ax_det.legend(loc="upper right", fontsize=8)
        ax_det.set_title(f"{res.archivo} | factor={factor:.0f}x | {res.tiempos_ms['total_ms']:.1f} ms")
        ax_det.axis("off")
        fig.canvas.draw_idle()

    slider.on_changed(lambda val: dibujar(int(val)))
    dibujar(0)
    plt.show()


def main() -> None:
    parser = argparse.ArgumentParser(description="Visualizador interactivo de detección de satélite")
    parser.add_argument("--dir", type=Path, required=True, help="Carpeta con secuencia PNG")
    parser.add_argument("--camera", choices=["RASA", "585MC"], default=None)
    parser.add_argument("--k", type=float, default=PARAMETROS_DEFECTO["k"])
    parser.add_argument("--min-pixels", type=int, default=PARAMETROS_DEFECTO["min_pixels"])
    parser.add_argument("--suavizado", type=float, default=PARAMETROS_DEFECTO["suavizado"])
    parser.add_argument("--confirmar", action="store_true")
    parser.add_argument("--suavizar-rasa", action="store_true")
    args = parser.parse_args()

    params = {
        **PARAMETROS_DEFECTO,
        "k": args.k,
        "min_pixels": args.min_pixels,
        "suavizado": args.suavizado,
        "confirmar": args.confirmar,
        "suavizar_rasa": args.suavizar_rasa,
    }
    ejecutar_visualizador(args.dir, args.camera, params)


if __name__ == "__main__":
    main()
