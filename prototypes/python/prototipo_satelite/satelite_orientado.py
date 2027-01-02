"""
Detección de satélite en la RASA con el método 'orientado' (issue #27). EN DESARROLLO.

Es satelite_estatico.py con un paso previo en la zona del haz láser:
  1. localiza el haz (región grande y alargada que brilla por encima del cielo);
  2. estima su dirección y hace un top-hat con segmentos orientados como él: el haz se mantiene
     y un punto (el satélite) queda en el residuo;
  3. divide ese residuo por el ruido esperado, que crece con el brillo;
  4. dentro del haz exige más SNR (K_HAZ) a cada mancha.
Al adquirir, da preferencia a un objeto que esté en la punta del haz. La región del haz no
cuenta para medir el movimiento de las estrellas: sus trozos se toman por estrellas y el
detector cree que la montura maniobra. Sin haz no cambia nada respecto a satelite_estatico.py.

Fallo conocido: si el haz satura en su punta, un objeto situado ahí queda oculto.

Uso (desde la raíz del repositorio; admite PNG, FIT y AVI):
  python prototypes/python/prototipo_satelite/satelite_orientado.py <serie> [--calientes <mapa.json>]
"""

from __future__ import annotations

import argparse
import json
import math
from pathlib import Path

import cv2
import numpy as np
from scipy import ndimage

import satelite_estatico as sat

K_HAZ = 7.0  # SNR de pico mínima de una mancha dentro del haz (fuera rige Config.k = 5)
AREA_HAZ = 3000  # px a partir de los cuales una región brillante se considera haz
ALARGAMIENTO_HAZ = 1.4  # razón de ejes mínima para tomar por haz una región brillante
LARGO_SEGMENTO = 9  # px del segmento del top-hat
ABANICO = (-0.24, -0.12, 0.0, 0.12, 0.24)  # rad alrededor del eje del haz
MARGEN_HAZ = 15  # dilatación del haz al medir las estrellas, en bloques de 4 px de media resolución


def mascara_haz(img: np.ndarray) -> np.ndarray:
    """Zona grande y alargada que brilla por encima del cielo (media resolución, devuelve tamaño completo).

    Se exige que sea alargada (momentos ponderados por el brillo) para no tomar por haz el
    resplandor de una estrella muy brillante.
    """
    media = ndimage.gaussian_filter(img[::2, ::2], 4)
    cielo = np.percentile(media, 10)
    etiquetas, _ = ndimage.label(media > cielo + 3.0)
    areas = np.bincount(etiquetas.ravel())
    areas[0] = 0
    valido = np.zeros(len(areas), bool)
    for i in np.nonzero(areas >= AREA_HAZ // 4)[0]:
        ys, xs = np.nonzero(etiquetas == i)
        v = np.linalg.eigvalsh(np.cov(np.stack([xs, ys]), aweights=media[ys, xs] - cielo))
        valido[i] = math.sqrt(v[1] / max(v[0], 1e-6)) >= ALARGAMIENTO_HAZ
    haz = valido[etiquetas]
    if haz.any():
        haz = ndimage.binary_dilation(haz, iterations=5)
    return np.repeat(np.repeat(haz, 2, 0), 2, 1)[:img.shape[0], :img.shape[1]]


def eje_de(ys: np.ndarray, xs: np.ndarray) -> tuple[float, float]:
    """Dirección principal (ux, uy) de un conjunto de píxeles."""
    _, vectores = np.linalg.eigh(np.cov(np.stack([xs, ys])))
    return float(vectores[0, -1]), float(vectores[1, -1])


def fondo_del_haz(img: np.ndarray, haz: np.ndarray) -> tuple[np.ndarray, tuple[float, float]]:
    """Top-hat: apertura con segmentos orientados como el haz. Lo alargado se queda; un punto desaparece.

    Se toma el máximo de las aperturas en un abanico de orientaciones porque el cono diverge.
    """
    ys, xs = np.nonzero(haz)
    ux, uy = eje_de(ys[::7], xs[::7])
    angulo = math.atan2(uy, ux)
    c = LARGO_SEGMENTO // 2
    aperturas = []
    for d in ABANICO:
        dx, dy = math.cos(angulo + d) * c, math.sin(angulo + d) * c
        segmento = np.zeros((2 * c + 1, 2 * c + 1), np.uint8)
        cv2.line(segmento, (round(c - dx), round(c - dy)), (round(c + dx), round(c + dy)), 1)
        aperturas.append(cv2.morphologyEx(img, cv2.MORPH_OPEN, segmento, borderType=cv2.BORDER_REPLICATE))
    return np.max(aperturas, axis=0), (ux, uy)


def quitar_haz(img: np.ndarray, haz: np.ndarray | None = None) -> np.ndarray:
    """Resta el fondo del haz y divide por el ruido esperado. Sin haz, no hace nada."""
    haz = mascara_haz(img) if haz is None else haz
    if haz.sum() < AREA_HAZ:
        return img
    abierta, _ = fondo_del_haz(img, haz)
    cielo = float(np.median(img[::4, ::4]))
    ruido_relativo = np.sqrt((np.maximum(abierta, cielo) + 6.25) / (cielo + 6.25))
    plano = (img - abierta) / ruido_relativo + cielo
    return np.where(haz, plano, img).astype(np.float32)


def punta_haz(img: np.ndarray, haz: np.ndarray | None = None) -> tuple[float, float] | None:
    """(x, y) del extremo estrecho de la parte brillante del haz, o None."""
    img = img.astype(np.float32)
    haz = mascara_haz(img) if haz is None else haz
    if haz.sum() < AREA_HAZ:
        return None
    suave = ndimage.gaussian_filter(img, 1.0)
    cielo = float(np.median(img[::4, ::4]))
    nucleo = haz & (suave > cielo + 0.5 * (float(np.percentile(suave[haz], 99)) - cielo))
    etiquetas, n = ndimage.label(nucleo)
    if n == 0:
        return None
    areas = np.bincount(etiquetas.ravel())
    areas[0] = 0
    ys, xs = np.nonzero(etiquetas == np.argmax(areas))
    if len(ys) < 200:
        return None
    ux, uy = eje_de(ys, xs)
    t = xs * ux + ys * uy
    u = ys * ux - xs * uy
    margen = 0.1 * (t.max() - t.min())
    extremos = (t <= t.min() + margen, t >= t.max() - margen)
    estrecho = min(extremos, key=lambda m: np.ptp(u[m]))
    signo = -1 if estrecho is extremos[0] else 1
    cima = (signo * t) >= (signo * t).max() - 6
    return float(xs[cima].mean()), float(ys[cima].mean())


def quitar_manchas_flojas(img: np.ndarray, manchas: list, x0: int, y0: int, k_haz: float,
                          haz: np.ndarray | None = None) -> list:
    """Descarta las manchas de dentro del haz cuyo pico no llega a k_haz sigmas."""
    haz = mascara_haz(img) if haz is None else haz
    if haz.sum() < AREA_HAZ:
        return manchas
    return [c for c in manchas if c.snr >= k_haz or not haz[c.y_pico - y0, c.x_pico - x0]]


def detectar(img: np.ndarray, cfg: sat.Config, x0: int = 0, y0: int = 0, fondo: np.ndarray | None = None):
    """Variante de satelite_estatico.detectar para las manchas del satélite."""
    img = img.astype(np.float32)
    haz = mascara_haz(img)
    manchas = sat.detectar(quitar_haz(img, haz), cfg, x0, y0, None)
    return quitar_manchas_flojas(img, manchas, x0, y0, K_HAZ, haz)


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
    """DetectorSatelite con la detección 'orientado' y el arreglo del haz lejos."""

    def __init__(self, cfg: sat.Config | None = None, calientes: list[tuple[int, int]] | None = None):
        super().__init__(cfg, calientes, detectar_manchas=detectar, buscar_estrellas=posiciones_sin_haz,
                         limpiar=quitar_haz, localizar_punta=punta_haz)


def main() -> None:
    ap = argparse.ArgumentParser(description="Detección de satélite RASA, método 'orientado'.")
    ap.add_argument("serie", type=Path)
    ap.add_argument("--calientes", type=Path, help="mapa de píxeles calientes")
    ap.add_argument("--centro", type=float, nargs=2, metavar=("X", "Y"), help="centro de búsqueda (px)")
    ap.add_argument("--saturacion", type=float, help="valor de píxel saturado (por defecto, según formato)")
    args = ap.parse_args()
    calientes = []
    if args.calientes:
        calientes = [tuple(p) for p in json.loads(args.calientes.read_text(encoding="utf-8"))]
    cfg = sat.Config(saturacion=args.saturacion)
    if args.centro:
        cfg.centro_busqueda = tuple(args.centro)
    det = DetectorOrientado(cfg, calientes)
    for nombre, img in sat.leer_fotogramas(sat.elegir_serie(args.serie)):
        r = det.procesar(img, nombre)
        pos = "-"
        if r.x is not None:
            d_az, d_el = sat.desvio_mount(r.x, r.y, img.shape[1], img.shape[0], cfg)
            pos = f"({r.x:8.2f},{r.y:8.2f}) dAz={d_az:+7.1f}\" dEl={d_el:+7.1f}\" snr={r.snr or 0:5.1f}"
        print(f"f{r.fotograma:03d} {r.estado:11s} {pos} haz={r.haz_visto}")


if __name__ == "__main__":
    main()
