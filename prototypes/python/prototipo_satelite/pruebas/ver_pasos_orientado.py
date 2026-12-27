"""
PRUEBA - RASA real: enseña paso a paso lo que hace 'orientado' en la misma muestra que
prueba_reales_orientado.py. Una hoja por fotograma con 6 paneles.

  python prototypes/python/prototipo_satelite/pruebas/ver_pasos_orientado.py <carpeta PINF> <carpeta de vídeos sueltos> <salida>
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
import ver_convoluciones as vc  # noqa: E402
from rasa_combinado import mascara_haz  # noqa: E402

pr, dr, menu, sat, conv = vc.pr, vc.dr, vc.menu, vc.sat, vc.conv
_quitar_haz = conv.quitar_haz
_antes = {}


def _anotar_entrada(img):
    _antes["img"] = img
    return _quitar_haz(img)


def fondo_a_lo_largo(img, haz):
    """Los mismos cálculos que conv.quitar_haz: dirección del haz y mediana a lo largo de él."""
    ys, xs = np.nonzero(haz)
    valores, vectores = np.linalg.eigh(np.cov(np.stack([xs[::7], ys[::7]])))
    ux, uy = vectores[:, np.argmax(valores)]
    pasos = [t for t in range(-33, 34, 4) if abs(t) >= 5]
    pila = np.stack([ndimage.shift(img, (t * uy, t * ux), order=1, mode="nearest") for t in pasos])
    return np.median(pila, axis=0), (ux, uy)


def procesar(tarea):
    serie, salida = tarea
    conv.quitar_haz = _anotar_entrada
    conv._detectar_original = vc._anotar
    conv.K_HAZ = 7
    ejecutor = menu.Ejecutor("RASA", ["orientado"], usar_calientes=True)
    total = min(pr.N, len(serie["rutas"])) if serie["tipo"] != "avi" else pr.N
    guardar = set(np.linspace(min(8, total - 1), total - 1, pr.GUARDAR).astype(int).tolist())
    nombre = "_".join((serie["partes"][0], serie["partes"][-1], serie["tipo"]))
    (salida / nombre).mkdir(parents=True, exist_ok=True)
    tmp = salida / f"_{nombre}.jpg"
    for i, (_, img) in enumerate(dr.fotogramas(serie)):
        if i >= total:
            break
        _antes.clear()
        vc._visto.clear()
        estado, p = ejecutor.procesar(img)["orientado"]
        if i not in guardar or "img" not in _antes:
            continue
        x0, y0 = dr.base_imagen(img, "RASA")[1:3]
        entrada = _antes["img"]
        filtrada, cfg, fondo = vc._visto["entrada"]
        haz = mascara_haz(entrada)
        hay = haz.sum() >= 3000
        lo, hi = np.percentile(entrada[::4, ::4], (1, 99.7))

        def gris(a):
            return Image.fromarray(np.clip((a - lo) / max(hi - lo, 8) * 255, 0, 255).astype(np.uint8)).convert("RGB")

        marcado = np.array(gris(entrada))
        umbral = np.full(entrada.shape, cfg.k, np.float32)
        if hay:
            marcado[haz] = (marcado[haz] * 0.5 + np.array((0, 90, 200)) * 0.5).astype(np.uint8)
            umbral[haz] = conv.K_HAZ
            a_lo_largo, (ux, uy) = fondo_a_lo_largo(entrada, haz)
            titulo3 = f"3. haz estimado (mediana a lo largo del eje {ux:.2f},{uy:.2f})"
        else:
            a_lo_largo, titulo3 = np.full(entrada.shape, lo, np.float32), "3. no hay haz: no se resta nada"

        pasos = [
            ("1. mediana de 5 fotogramas (entrada)", gris(entrada), "nada", None),
            ("2. zona del haz (azul)" if hay else "2. no se detecta haz", Image.fromarray(marcado), "nada", None),
            (titulo3, gris(a_lo_largo), "nada", None),
            ("4. entrada - haz, dividido por el ruido", gris(filtrada), "nada", None),
            ("5. suavizado y en sigmas; rojo = supera umbral", vc.panel_snr(vc.mapa_snr(filtrada, cfg, fondo), umbral), "nada", None),
            ("6. decisión", gris(entrada), estado, p),
        ]
        paneles = []
        for titulo, vista, est, pos in pasos:
            dr.pintar((vista, x0, y0, 1.0), f"{titulo}  |  {nombre} f{i}", est, pos, tmp)
            paneles.append(Image.open(tmp).convert("RGB"))
        w, h = paneles[0].size
        hoja = Image.new("RGB", (3 * w + 20, 2 * h + 10), (0, 80, 255))
        for k, panel in enumerate(paneles):
            hoja.paste(panel, ((k % 3) * (w + 10), (k // 3) * (h + 10)))
        hoja.save(salida / nombre / f"f{i:03d}.jpg", quality=85)
    tmp.unlink(missing_ok=True)
    return nombre


def main() -> None:
    ap = argparse.ArgumentParser(description="Pasos de 'orientado' en fotos reales.")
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
