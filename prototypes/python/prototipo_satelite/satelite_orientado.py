"""
Detección de satélite en la RASA con el método 'orientado' (issue #27). EN DESARROLLO.

Es satelite_estatico.py con un paso previo en la zona del haz láser:
  1. localiza el haz (región grande que brilla por encima del cielo);
  2. estima su dirección y, para cada píxel, toma la mediana de sus vecinos A LO LARGO de
     ella: el haz se mantiene y un punto (el satélite) desaparece;
  3. resta esa estimación y divide por el ruido esperado, que crece con el brillo;
  4. dentro del haz exige más SNR (K_HAZ) a cada mancha.
Además, la región del haz no cuenta para medir el movimiento de las estrellas: sus trozos se
toman por estrellas y el detector cree que la montura maniobra.
Sin haz no cambia nada respecto a satelite_estatico.py.

Fallos conocidos: un objeto en la punta del haz casi desaparece, y el resplandor de una
estrella muy brillante se toma por haz y deforma la estrella.

Uso (desde la raíz del repositorio; admite PNG, FIT y AVI):
  python prototypes/python/prototipo_satelite/satelite_orientado.py <serie> [--calientes <mapa.json>]
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path

import numpy as np
from scipy import ndimage

import satelite_estatico as sat

K_HAZ = 7.0  # SNR de pico mínima de una mancha dentro del haz (fuera rige Config.k = 5)
AREA_HAZ = 3000  # px a partir de los cuales una región brillante se considera haz
MARGEN_HAZ = 15  # dilatación del haz al medir las estrellas, en bloques de 4 px de media resolución

_detectar_original = sat.detectar


def mascara_haz(img: np.ndarray) -> np.ndarray:
    """Zona grande que brilla por encima del cielo (media resolución, devuelve tamaño completo)."""
    media = ndimage.gaussian_filter(img[::2, ::2], 4)
    etiquetas, _ = ndimage.label(media > np.percentile(media, 10) + 3.0)
    areas = np.bincount(etiquetas.ravel())
    areas[0] = 0
    haz = ndimage.binary_dilation((areas >= AREA_HAZ // 4)[etiquetas], iterations=5)
    return np.repeat(np.repeat(haz, 2, 0), 2, 1)[:img.shape[0], :img.shape[1]]


def quitar_haz(img: np.ndarray) -> np.ndarray:
    """Resta la mediana de muestras tomadas a lo largo del eje del haz. Sin haz, no hace nada."""
    haz = mascara_haz(img)
    if haz.sum() < AREA_HAZ:
        return img
    ys, xs = np.nonzero(haz)
    valores, vectores = np.linalg.eigh(np.cov(np.stack([xs[::7], ys[::7]])))
    ux, uy = vectores[:, np.argmax(valores)]
    # Se salta el centro (+-5 px) para que un satélite no se reste a sí mismo.
    pasos = [t for t in range(-33, 34, 4) if abs(t) >= 5]
    pila = np.stack([ndimage.shift(img, (t * uy, t * ux), order=1, mode="nearest") for t in pasos])
    a_lo_largo = np.median(pila, axis=0)
    cielo = float(np.median(img[::4, ::4]))
    ruido_relativo = np.sqrt((np.maximum(a_lo_largo, cielo) + 6.25) / (cielo + 6.25))
    plano = (img - a_lo_largo) / ruido_relativo + cielo
    return np.where(haz, plano, img).astype(np.float32)


def quitar_manchas_flojas(img: np.ndarray, manchas: list, x0: int, y0: int, k_haz: float) -> list:
    """Descarta las manchas de dentro del haz cuyo pico no llega a k_haz sigmas."""
    haz = mascara_haz(img)
    if haz.sum() < AREA_HAZ:
        return manchas
    return [c for c in manchas if c.snr >= k_haz or not haz[c.y_pico - y0, c.x_pico - x0]]


def detectar(img: np.ndarray, cfg: sat.Config, x0: int = 0, y0: int = 0, fondo: np.ndarray | None = None):
    """Sustituto de satelite_estatico.detectar."""
    if cfg.min_area >= 100:  # pasada que busca el haz: sin cambios
        return _detectar_original(img, cfg, x0, y0, fondo)
    img = img.astype(np.float32)
    manchas = _detectar_original(quitar_haz(img), cfg, x0, y0, None)
    return quitar_manchas_flojas(img, manchas, x0, y0, K_HAZ)


def posiciones_sin_haz(img: np.ndarray, cfg: sat.Config, maximo: int = 120) -> np.ndarray:
    """Como satelite_estatico.posiciones_brillantes, pero descarta la región del haz antes de ordenar."""
    sub = img[::2, ::2]
    muestra = sub[::4, ::4].astype(np.float32)
    fondo = float(np.median(muestra))
    sigma = max(1.4826 * float(np.median(np.abs(muestra - fondo))), 1.0)
    mascara = sub > fondo + 5 * sigma
    cx, cy, r = cfg.centro_busqueda[0] / 2, cfg.centro_busqueda[1] / 2, cfg.semilado_roi / 2
    mascara[max(0, int(cy - r)):, max(0, int(cx - r)):int(cx + r)] = False

    # El haz: toda la región que brilla por encima del cielo en una versión muy suavizada,
    # no solo las manchas grandes (sus bordes se rompen en miles de motas).
    region = mascara_haz(sub.astype(np.float32))
    if region.any():
        ancha = ndimage.binary_dilation(region[::4, ::4], iterations=MARGEN_HAZ)
        mascara &= ~np.repeat(np.repeat(ancha, 4, 0), 4, 1)[:mascara.shape[0], :mascara.shape[1]]

    etiquetas, n = ndimage.label(mascara, structure=np.ones((3, 3)))
    if n == 0:
        return np.empty((0, 2))
    areas = np.bincount(etiquetas.ravel())[1:]
    cortes = ndimage.find_objects(etiquetas)
    orden = [i for i in np.argsort(areas)[::-1][:maximo] if areas[i] >= 3]
    return np.array([(cortes[i][1].start + cortes[i][1].stop - 1, cortes[i][0].start + cortes[i][0].stop - 1)
                     for i in orden], dtype=np.float64).reshape(-1, 2)


class DetectorOrientado(sat.DetectorSatelite):
    """DetectorSatelite que usa la detección 'orientado' y el arreglo del haz lejos mientras procesa."""

    def procesar(self, *args, **kwargs):
        anteriores = sat.detectar, sat.posiciones_brillantes
        sat.detectar, sat.posiciones_brillantes = detectar, posiciones_sin_haz
        try:
            return super().procesar(*args, **kwargs)
        finally:
            sat.detectar, sat.posiciones_brillantes = anteriores


def main() -> None:
    ap = argparse.ArgumentParser(description="Detección de satélite RASA, método 'orientado'.")
    ap.add_argument("serie", type=Path)
    ap.add_argument("--calientes", type=Path, help="mapa de píxeles calientes")
    args = ap.parse_args()
    calientes = []
    if args.calientes:
        calientes = [tuple(p) for p in json.loads(args.calientes.read_text(encoding="utf-8"))]
    det = DetectorOrientado(sat.Config(), calientes)
    for nombre, img in sat.leer_fotogramas(sat.elegir_serie(args.serie)):
        r = det.procesar(img, nombre)
        pos = "-" if r.x is None else f"({r.x:8.2f},{r.y:8.2f}) snr={r.snr or 0:5.1f}"
        print(f"f{r.fotograma:03d} {r.estado:11s} {pos} haz={r.haz_visto}")


if __name__ == "__main__":
    main()
