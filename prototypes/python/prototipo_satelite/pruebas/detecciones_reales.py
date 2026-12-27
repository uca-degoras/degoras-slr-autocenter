"""
Pasa todos los algoritmos por todas las fotos (PNG, FIT) y vídeos (AVI) reales y guarda
recortes con las detecciones, una carpeta por algoritmo.

  python prototypes/python/prototipo_satelite/pruebas/detecciones_reales.py <carpeta PINF> <carpeta de vídeos sueltos> <salida> [--procesos 8]

Círculo continuo = confirmado; discontinuo = candidato sin confirmar. Se procesan todos los
fotogramas; de los vídeos se guarda 1 imagen de cada 10. No modifica los datos de entrada.
Cada serie terminada deja un CSV en <salida>/registro: al relanzar, esas se saltan.
"""

from __future__ import annotations

import argparse
import csv
import math
import struct
import sys
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parent))
import huella  # noqa: E402
import menu_satelites as menu  # noqa: E402

sat = menu.sat
CADA_VIDEO = 10
COLOR = {"confirmado": (0, 255, 0), "candidato": (255, 200, 0)}


def camara_de(carpeta_camara: str) -> str:
    return "RASA" if carpeta_camara == "Celestron" else "585MC"


def ancho_avi(ruta: Path) -> int:
    with ruta.open("rb") as f:
        cabecera = f.read(1 << 16)
    i = cabecera.find(b"strf")
    return struct.unpack("<i", cabecera[i + 12:i + 16])[0]


def buscar_series(pinf: Path, sueltos: Path) -> list[dict]:
    series = []
    for cam in ("Celestron", "Rx"):
        for carpeta in sorted(p for p in (pinf / cam).rglob("*") if p.is_dir()):
            partes = carpeta.relative_to(pinf / cam).parts
            ficheros = sorted(p for p in carpeta.iterdir() if p.is_file())
            for tipo, ext in (("png", ".png"), ("fit", ".fit")):
                fs = [p for p in ficheros if p.suffix.lower() == ext]
                if fs:
                    series.append(dict(cam=cam, partes=partes, tipo=tipo, rutas=fs))
            for v in (p for p in ficheros if p.suffix.lower() == ".avi"):
                series.append(dict(cam=cam, partes=(*partes, v.stem), tipo="avi", rutas=[v]))
    # Vídeos grandes descargados sueltos: su .txt dentro de PINF dice de qué objetivo son.
    for v in sorted(sueltos.glob("*.AVI")):
        cam = "Celestron" if ancho_avi(v) == 6248 else "Rx"
        marca = v.stem.rsplit("-", 1)[0]  # 2026-10-28-1847_4-CapObj
        txt = sorted((pinf / cam).rglob(f"{marca}.AVI.txt"))
        partes = txt[0].parent.relative_to(pinf / cam).parts if txt else ("sin_identificar",)
        series.append(dict(cam=cam, partes=(*partes, v.stem), tipo="avi", rutas=[v]))
    return series


def fotogramas(serie: dict):
    """(nombre, imagen 2D en escala 0-255)."""
    if serie["tipo"] == "png":
        for p in serie["rutas"]:
            yield p.stem, sat.leer_png(p)
    elif serie["tipo"] == "fit":
        from astropy.io import fits

        for p in serie["rutas"]:
            yield p.stem, (fits.getdata(p).astype(np.float32) / 256.0)
    else:
        import cv2

        cv2.setNumThreads(1)
        video = cv2.VideoCapture(str(serie["rutas"][0]))
        i = 0
        while True:
            ok, img = video.read()
            if not ok:
                break
            yield f"f{i:05d}", img[:, :, 0] if img.ndim == 3 else img
            i += 1
        video.release()


def estirar(img: np.ndarray) -> np.ndarray:
    lo, hi = np.percentile(img[::4, ::4], (1, 99.7))
    return np.clip((img.astype(np.float32) - lo) / max(hi - lo, 8) * 255, 0, 255).astype(np.uint8)


def base_imagen(img: np.ndarray, camara: str):
    """(imagen para pintar, x0, y0, escala): píxel pintado = (x - x0) * escala."""
    if camara == "RASA":
        roi, x0, y0 = sat.recortar_roi(img, sat.Config())
        return Image.fromarray(estirar(roi)).convert("RGB"), x0, y0, 1.0
    r, b = img[0::2, 0::2], img[1::2, 1::2]
    g = (img[0::2, 1::2].astype(np.float32) + img[1::2, 0::2]) / 2
    rgb = np.stack([r.astype(np.float32), g, b.astype(np.float32)], axis=-1)
    return Image.fromarray(estirar(rgb)), 0, 0, 0.5


def pintar(base, titulo: str, estado: str, p, destino: Path) -> None:
    fondo, x0, y0, escala = base
    im = fondo.copy()
    d = ImageDraw.Draw(im)
    if p is None:
        texto, color = "sin detección", (255, 90, 90)
    else:
        color = COLOR[estado]
        texto = f"{estado.upper()} ({p[0]:.0f}, {p[1]:.0f})"
        u, v, r = (p[0] - x0) * escala, (p[1] - y0) * escala, 18
        caja = [u - r, v - r, u + r, v + r]
        if estado == "confirmado":
            d.ellipse(caja, outline=color, width=3)
        else:
            for a in range(0, 360, 40):
                d.arc(caja, a, a + 20, fill=color, width=3)
    d.rectangle([0, 0, im.width, 18], fill=(0, 0, 0))
    d.text((6, 3), f"{titulo}  |  {texto}", fill=color)
    destino.parent.mkdir(parents=True, exist_ok=True)
    im.save(destino, quality=85)


def nombre_serie(serie: dict) -> str:
    return "__".join((serie["cam"], *serie["partes"], serie["tipo"]))


def procesar_serie(tarea):
    serie, salida, mapa = tarea
    camara = camara_de(serie["cam"])
    algoritmos = menu.ALG_RASA if camara == "RASA" else menu.ALG_585
    ejecutor = menu.Ejecutor(camara, algoritmos, usar_calientes=True, mapa=mapa)
    rel = Path(serie["cam"], *serie["partes"])
    filas = []
    for i, (nombre, img) in enumerate(fotogramas(serie)):
        marcas = ejecutor.procesar(img)
        guardar = serie["tipo"] != "avi" or i % CADA_VIDEO == CADA_VIDEO - 1
        base = base_imagen(img, camara) if guardar else None
        for alg, (estado, p) in marcas.items():
            visto = estado if p is not None else "nada"
            filas.append([nombre_serie(serie), camara, alg, i, nombre, visto,
                          "" if p is None else f"{p[0]:.1f}", "" if p is None else f"{p[1]:.1f}"])
            if guardar:
                pintar(base, f"{alg}  {'/'.join(serie['partes'])}  fotograma {i}", estado, p,
                       salida / alg / rel / f"{nombre}.jpg")
    registro = salida / "registro" / f"{nombre_serie(serie)}.csv"
    temporal = registro.with_suffix(".tmp")
    with temporal.open("w", newline="", encoding="utf-8") as f:
        csv.writer(f).writerows(filas)
    temporal.replace(registro)
    return nombre_serie(serie), len(filas) // len(algoritmos)


def informe(salida: Path) -> None:
    g = defaultdict(list)
    for ruta in sorted((salida / "registro").glob("*.csv")):
        with ruta.open(encoding="utf-8") as f:
            for serie, camara, alg, _, _, estado, x, y in csv.reader(f):
                g[camara, serie, alg].append((estado, x, y))
    out = ["# Detecciones en las fotos y vídeos reales\n\n",
           "No hay posición verdadera: la tabla dice cuánto marca cada algoritmo y si la marca se queda "
           "en el mismo sitio, no si es el satélite. Las series `STAR_*` son estrellas.\n\n",
           "`Dispersión` = mediana de la distancia de las detecciones confirmadas a su posición mediana. "
           "Un objetivo seguido debería dar pocos píxeles.\n\n",
           "| Cámara | Serie | Algoritmo | Fotogramas | Confirmados | Posición mediana | Dispersión px |\n",
           "|---|---|---|---|---|---|---|\n"]
    for (camara, serie, alg), v in sorted(g.items()):
        ps = [(float(x), float(y)) for e, x, y in v if e == "confirmado"]
        pos, disp = "-", "-"
        if ps:
            m = np.median(np.array(ps), axis=0)
            pos = f"({m[0]:.0f}, {m[1]:.0f})"
            disp = f"{np.median([math.dist(p, m) for p in ps]):.1f}"
        nombre = serie.replace("__", " / ")
        out.append(f"| {camara} | {nombre} | {alg} | {len(v)} | {len(ps)} | {pos} | {disp} |\n")
    totales = defaultdict(lambda: [0, 0, 0])  # (cámara, algoritmo, estrella) -> series, fotogramas, confirmados
    for (camara, serie, alg), v in g.items():
        n = totales[camara, alg, "STAR_" in serie]
        n[0] += 1
        n[1] += len(v)
        n[2] += sum(e == "confirmado" for e, _, _ in v)
    out.append("\n## Totales\n\n| Cámara | Algoritmo | Series de | Series | Fotogramas | Confirmados |\n|---|---|---|---|---|---|\n")
    for (camara, alg, estrella), (series, fotos, conf) in sorted(totales.items()):
        out.append(f"| {camara} | {alg} | {'estrellas' if estrella else 'satélites'} | {series} | {fotos} | {conf} |\n")
    (salida / "reporte_reales.md").write_text("".join(out), encoding="utf-8")


def main() -> None:
    ap = argparse.ArgumentParser(description="Detecciones sobre los datos reales.")
    ap.add_argument("pinf", type=Path)
    ap.add_argument("sueltos", type=Path)
    ap.add_argument("salida", type=Path)
    ap.add_argument("--procesos", type=int, default=8)
    ap.add_argument("--calientes", type=Path, default=menu.CALIENTES, help="mapa de píxeles calientes de la RASA")
    ap.add_argument("--listar", action="store_true", help="solo enseñar las series encontradas")
    args = ap.parse_args()

    series = buscar_series(args.pinf, args.sueltos)
    if args.listar:
        for s in series:
            print(nombre_serie(s), len(s["rutas"]))
        print(len(series), "series")
        return
    if not args.calientes.is_file():
        ap.error(f"no existe el mapa {args.calientes}")
    (args.salida / "registro").mkdir(parents=True, exist_ok=True)
    huella.comprobar(args.salida / "registro" / "huella", any((args.salida / "registro").glob("*.csv")),
                     calientes=menu.leer_calientes(args.calientes))
    pendientes = [s for s in series if not (args.salida / "registro" / f"{nombre_serie(s)}.csv").exists()]
    pendientes.sort(key=lambda s: sum(p.stat().st_size for p in s["rutas"]), reverse=True)
    print(f"{len(pendientes)} series por hacer de {len(series)}", flush=True)
    fallos = []
    with ProcessPoolExecutor(args.procesos) as ex:
        futuros = {ex.submit(procesar_serie, (s, args.salida, args.calientes)): s for s in pendientes}
        for n, f in enumerate(as_completed(futuros), 1):
            try:
                nombre, cuantos = f.result()
                print(f"{n}/{len(pendientes)} {nombre}: {cuantos} fotogramas", flush=True)
            except Exception as e:  # una serie rota no para el resto
                fallos.append(nombre_serie(futuros[f]))
                print(f"FALLO {fallos[-1]}: {type(e).__name__}: {e}", flush=True)
    informe(args.salida)
    print(f"Terminado. {len(fallos)} series fallidas.")


if __name__ == "__main__":
    main()
