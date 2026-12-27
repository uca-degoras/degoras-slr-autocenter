"""
PRUEBA - detección de satélite (RASA) con convoluciones. No modifica satelite_estatico.py:
reutiliza su detector y solo cambia la imagen sobre la que se buscan las manchas.

Métodos (--metodo):
  actual    sin convolución añadida (el detector tal cual)
  resta     imagen - media local 61x61 (quita lo que varía despacio: fondo y parte del haz)
  dog       diferencia de gaussianas (sigma 1 - sigma 4): realza manchas del tamaño de la PSF
  hessiano  determinante del hessiano: responde a PUNTOS (curvatura en las dos direcciones)
            y casi nada a líneas o bordes, como los del haz
  adaptado  filtro adaptado: gaussiana del tamaño de una estrella menos la media local
  orientado quita el haz: estima su dirección y resta la mediana tomada A LO LARGO de él;
            dentro del haz divide además por el ruido esperado (crece con el brillo)

Uso (desde la raíz del repositorio):
  python prototypes/python/prototipo_satelite/pruebas/deteccion_convoluciones.py <serie> --metodo dog [--calientes prototypes/python/prototipo_satelite/pruebas/calientes_rasa.json]

La pasada que detecta el haz no se toca.

Resultado en sintéticas (24/12/2026, aciertos a <=3 px de 30 fotogramas, haz con la punta 100+ px
por encima del satélite, laser-snr 75): dentro del haz, hessiano 27/30 con SNR 6 y 30/30 con SNR 8;
dog 30/30 desde SNR 15; actual y resta no lo ven. PERO sin satélite hessiano confirma falsos en
15-24 de 30 fotogramas y dog en 16-19 con haz: no usar tal cual, falta ajustar el umbral.
"""

from __future__ import annotations

import argparse
import json
import sys
from dataclasses import replace
from pathlib import Path

import numpy as np
from scipy import ndimage

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import satelite_estatico as sat  # noqa: E402
from satelite_orientado import quitar_haz, quitar_manchas_flojas  # noqa: E402

METODOS = ("actual", "resta", "dog", "hessiano")
NUEVOS = ("adaptado", "orientado")
SIGMA_ESTRELLA = 0.8  # px; con seeing de 2,7" en la RASA la estrella tiene sigma ~0,6
K_HAZ = None  # solo 'orientado': SNR de pico mínima de una mancha dentro del haz
_detectar_original = sat.detectar


def filtrar(img: np.ndarray, metodo: str) -> np.ndarray:
    img = img.astype(np.float32)
    if metodo == "adaptado":
        return ndimage.gaussian_filter(img, SIGMA_ESTRELLA) - ndimage.uniform_filter(img, 15)
    if metodo == "orientado":
        return quitar_haz(img)
    if metodo == "resta":
        return img - ndimage.uniform_filter(img, 61)
    if metodo == "dog":
        return ndimage.gaussian_filter(img, 1.0) - ndimage.gaussian_filter(img, 4.0)
    if metodo == "hessiano":
        s = 1.2
        dyy = ndimage.gaussian_filter(img, s, order=(2, 0))
        dxx = ndimage.gaussian_filter(img, s, order=(0, 2))
        dxy = ndimage.gaussian_filter(img, s, order=(1, 1))
        det = np.where((dxx < 0) & (dyy < 0), dxx * dyy - dxy * dxy, 0.0)  # solo máximos
        resp = np.sqrt(np.maximum(det, 0.0))
        # Se reescala para que el ruido quede en unas pocas unidades: detectar() impone un
        # sigma mínimo de 0.5, pensado para imágenes en ADU.
        escala = float(np.percentile(resp[::4, ::4], 84))
        return (resp * (3.0 / max(escala, 1e-6))).astype(np.float32)
    return img


def usar_metodo(metodo: str) -> None:
    """Sustituye sat.detectar por una versión que filtra antes. 'actual' la restaura."""
    if metodo == "actual":
        sat.detectar = _detectar_original
        return

    def detectar(img, cfg, x0=0, y0=0, fondo=None):
        if cfg.min_area >= 100:  # pasada del haz (usa un área mínima grande)
            return _detectar_original(img, cfg, x0, y0, fondo)
        if metodo == "adaptado":  # ya va suavizado por el propio filtro
            cfg = replace(cfg, sigma_suavizado=0.0)
        manchas = _detectar_original(filtrar(img, metodo), cfg, x0, y0, None)
        if metodo == "orientado" and K_HAZ is not None:
            manchas = quitar_manchas_flojas(img, manchas, x0, y0, K_HAZ)
        return manchas

    sat.detectar = detectar


def main() -> None:
    ap = argparse.ArgumentParser(description="Detección de satélite RASA con convoluciones (prueba).")
    ap.add_argument("serie", type=Path)
    ap.add_argument("--metodo", choices=METODOS + NUEVOS, default="dog")
    ap.add_argument("--calientes", type=Path)
    args = ap.parse_args()

    usar_metodo(args.metodo)
    calientes = []
    if args.calientes:
        calientes = [tuple(p) for p in json.loads(args.calientes.read_text(encoding="utf-8"))]
    det = sat.DetectorSatelite(sat.Config(), calientes)
    for nombre_foto, img in sat.leer_fotogramas(sat.elegir_serie(args.serie)):
        r = det.procesar(img, nombre_foto)
        pos = "-" if r.x is None else f"({r.x:8.2f},{r.y:8.2f}) snr={r.snr or 0:5.1f}"
        print(f"f{r.fotograma:03d} {r.estado:11s} {pos} haz={r.haz_visto}")


if __name__ == "__main__":
    main()
