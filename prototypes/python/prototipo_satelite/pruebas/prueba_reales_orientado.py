"""
PRUEBA RÁPIDA - RASA real: 'actual' (izquierda) frente a 'orientado' con SNR 7 dentro del haz y el
arreglo del haz lejos (derecha), sobre los primeros 30 fotogramas de unas pocas series.

  python prototypes/python/prototipo_satelite/pruebas/prueba_reales_orientado.py <carpeta PINF> <carpeta de vídeos sueltos> <salida>
"""

from __future__ import annotations

import argparse
import math
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import detecciones_reales as dr  # noqa: E402
import rasa_sin_haz_en_campo as arreglo  # noqa: E402
from rasa_combinado import mascara_haz  # noqa: E402

menu, sat, conv = dr.menu, dr.sat, dr.menu.conv
ORIGINAL = sat.posiciones_brillantes
N = 30
GUARDAR = 6  # imágenes por serie, repartidas a partir del fotograma 8
ELEGIDAS = ("ETALON2__2026-10-28_18_11_17Z__png", "LAGEOS2__2026-10-28_19_42_57Z__png",
            "STARLETTE__2026-10-28_18_28_15Z__png", "HY2B__2026-10-28_18_56_40Z__png",
            "TERRASARX__2026-10-28_18_42_08Z__png", "1815_5-CapObj-002__avi",
            "1813_5-CapObj-009__avi", "1840_4-CapObj-025__avi")


def procesar(tarea):
    serie, salida = tarea
    conv.K_HAZ = 7
    dets = {a: menu.Ejecutor("RASA", [a], usar_calientes=True) for a in ("actual", "orientado")}
    total = min(N, len(serie["rutas"])) if serie["tipo"] != "avi" else N
    guardar = set(np.linspace(min(8, total - 1), total - 1, GUARDAR).astype(int).tolist())
    nombre = "_".join((serie["partes"][0], serie["partes"][-1], serie["tipo"]))
    marcas = {a: [] for a in dets}
    con_haz = 0
    for i, (_, img) in enumerate(dr.fotogramas(serie)):
        if i >= total:
            break
        base = dr.base_imagen(img, "RASA") if i in guardar else None
        con_haz += mascara_haz(sat.recortar_roi(img, sat.Config())[0].astype(np.float32)).sum() >= 3000
        paneles = []
        for a, ejecutor in dets.items():
            sat.posiciones_brillantes = arreglo.posiciones_sin_haz if a == "orientado" else ORIGINAL
            estado, p = ejecutor.procesar(img)[a]
            marcas[a].append(p if estado == "confirmado" else None)
            if base:
                tmp = salida / f"_{nombre}_{a}.jpg"
                dr.pintar(base, f"{a}{' 7' if a == 'orientado' else ''}  {nombre}  f{i}", estado, p, tmp)
                paneles.append(Image.open(tmp).convert("RGB"))
                tmp.unlink()
        if paneles:
            junto = Image.new("RGB", (paneles[0].width * 2 + 10, paneles[0].height), (255, 0, 0))
            junto.paste(paneles[0], (0, 0))
            junto.paste(paneles[1], (paneles[0].width + 10, 0))
            (salida / nombre).mkdir(parents=True, exist_ok=True)
            junto.save(salida / nombre / f"f{i:03d}.jpg", quality=85)
    filas = []
    for a, ps in marcas.items():
        v = [p for p in ps if p is not None]
        pos = "-"
        if v:
            m = np.median(np.array(v), axis=0)
            pos = f"({m[0]:.0f}, {m[1]:.0f}) disp {np.median([math.dist(p, m) for p in v]):.1f}"
        filas.append(f"{nombre:45s} {a:10s} confirmados {len(v):2d}/{len(ps)} {pos}   haz en {con_haz}")
    return "\n".join(filas)


def main() -> None:
    ap = argparse.ArgumentParser(description="Prueba rápida de 'orientado' en fotos reales.")
    ap.add_argument("pinf", type=Path)
    ap.add_argument("sueltos", type=Path)
    ap.add_argument("salida", type=Path)
    args = ap.parse_args()
    args.salida.mkdir(parents=True, exist_ok=True)
    series = [s for s in dr.buscar_series(args.pinf, args.sueltos)
              if s["cam"] == "Celestron" and dr.nombre_serie(s).endswith(ELEGIDAS)]
    print(len(series), "series", flush=True)
    with ProcessPoolExecutor(4) as ex:
        texto = "\n".join(ex.map(procesar, [(s, args.salida) for s in series]))
    print(texto)
    (args.salida / "resumen.txt").write_text(texto + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
