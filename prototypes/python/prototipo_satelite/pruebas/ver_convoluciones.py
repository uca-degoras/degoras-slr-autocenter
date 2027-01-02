"""
PRUEBA - RASA real: enseña lo que ve cada kernel en la misma muestra que
prueba_reales_orientado.py. Una imagen por fotograma: el original y, por algoritmo, el mapa
SNR que se compara con el umbral (gris 0..10 sigmas; en rojo lo que lo supera) con su marca.

  python prototypes/python/prototipo_satelite/pruebas/ver_convoluciones.py <carpeta PINF> <carpeta de vídeos sueltos> <salida>
"""

from __future__ import annotations

import argparse
import sys
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import ndimage

sys.path.insert(0, str(Path(__file__).resolve().parent))
import prueba_reales_orientado as pr  # noqa: E402
from rasa_combinado import mascara_haz  # noqa: E402

dr, menu, sat, conv = pr.dr, pr.menu, pr.sat, pr.conv
ALGORITMOS = ("actual", "resta", "dog", "hessiano", "adaptado", "orientado")

_original = conv._detectar_original
_visto = {}


def _anotar(img, cfg, x0=0, y0=0, fondo=None):
    if cfg.min_area < 100:  # la pasada del satélite, no la del haz
        _visto["entrada"] = (img, cfg, fondo)
    return _original(img, cfg, x0, y0, fondo)


def mapa_snr(img, cfg, fondo) -> np.ndarray:
    """Los mismos pasos que sat.detectar, hasta justo antes de umbralizar."""
    if fondo is None:
        fondo, _ = sat.fondo_y_ruido(img, cfg.tam_celda)
    suave = ndimage.gaussian_filter(img - fondo, cfg.sigma_suavizado)
    _, sigma = sat.fondo_y_ruido(suave, cfg.tam_celda)
    return suave / np.maximum(sigma, 0.5)


def panel_snr(snr, umbral) -> Image.Image:
    gris = np.clip(snr * 25.5, 0, 255).astype(np.uint8)
    rgb = np.stack([gris] * 3, axis=-1)
    rgb[snr > umbral] = (255, 0, 0)
    return Image.fromarray(rgb)


def procesar(tarea):
    serie, salida = tarea
    conv._detectar_original = _anotar
    conv.K_HAZ = 7
    ejecutores = {a: menu.Ejecutor("RASA", [a], usar_calientes=True) for a in ALGORITMOS}
    total = min(pr.N, len(serie["rutas"])) if serie["tipo"] != "avi" else pr.N
    guardar = set(np.linspace(min(8, total - 1), total - 1, pr.GUARDAR).astype(int).tolist())
    nombre = "_".join((serie["partes"][0], serie["partes"][-1], serie["tipo"]))
    (salida / nombre).mkdir(parents=True, exist_ok=True)
    tmp = salida / f"_{nombre}.jpg"
    for i, (_, img) in enumerate(dr.fotogramas(serie)):
        if i >= total:
            break
        base = dr.base_imagen(img, "RASA") if i in guardar else None
        paneles = []
        if base:
            dr.pintar(base, f"original  {nombre}  f{i}", "nada", None, tmp)
            paneles.append(Image.open(tmp).convert("RGB"))
        for a, ejecutor in ejecutores.items():
            _visto.clear()
            estado, p = ejecutor.procesar(img)[a]
            if not base:
                continue
            titulo, umbral = a, sat.Config().k
            if "entrada" in _visto:
                entrada, cfg, fondo = _visto["entrada"]
                snr = mapa_snr(entrada, cfg, fondo)
                umbral = np.full(snr.shape, cfg.k, np.float32)
                if a == "orientado":
                    roi = sat.recortar_roi(img, sat.Config())[0].astype(np.float32)
                    haz = mascara_haz(roi)
                    if haz.sum() >= 3000 and haz.shape == snr.shape:
                        umbral[haz] = conv.K_HAZ
                        titulo = "orientado (umbral 7 en el haz)"
                vista = panel_snr(snr, umbral)
            else:
                titulo, vista = f"{a} (sin imagen en este fotograma)", Image.new("RGB", base[0].size)
            dr.pintar((vista, *base[1:]), titulo, estado, p, tmp)
            paneles.append(Image.open(tmp).convert("RGB"))
        if paneles:
            w, h = paneles[0].size
            hoja = Image.new("RGB", (4 * w + 30, 2 * h + 10), (0, 80, 255))
            for k, panel in enumerate(paneles):
                hoja.paste(panel, ((k % 4) * (w + 10), (k // 4) * (h + 10)))
            hoja.save(salida / nombre / f"f{i:03d}.jpg", quality=85)
    tmp.unlink(missing_ok=True)
    return nombre


def main() -> None:
    ap = argparse.ArgumentParser(description="Lo que ve cada convolución en fotos reales.")
    ap.add_argument("pinf", type=Path)
    ap.add_argument("sueltos", type=Path)
    ap.add_argument("salida", type=Path)
    args = ap.parse_args()
    args.salida.mkdir(parents=True, exist_ok=True)
    series = [s for s in dr.buscar_series(args.pinf, args.sueltos)
              if s["cam"] == "Celestron" and dr.nombre_serie(s).endswith(pr.ELEGIDAS)]
    print(len(series), "series", flush=True)
    with ProcessPoolExecutor(4) as ex:
        for f in as_completed([ex.submit(procesar, (s, args.salida)) for s in series]):
            print("hecha", f.result(), flush=True)


if __name__ == "__main__":
    main()
