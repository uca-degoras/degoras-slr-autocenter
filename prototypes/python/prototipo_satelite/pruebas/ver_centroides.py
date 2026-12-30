"""
PRUEBA - figura para VER los centroides. Una fila por caso: a la izquierda el objeto, a la
derecha una ampliación de unos pocos píxeles con la posición de cada técnica.

  python prototypes/python/prototipo_satelite/pruebas/ver_centroides.py <salida.png> [--real <serie>]

Los casos sintéticos tienen verdad (cruz blanca). Con --real se añade una serie real de la
RASA, sin verdad.
"""

from __future__ import annotations

import argparse
import json
import math
import sys
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import centroide_y_coste as cc  # noqa: E402

menu, sat, so = cc.menu, cc.sat, cc.so
FOTOGRAMA = 15
LADO = 420  # px de cada panel
CASOS = (("RASA", "sin", 15, "RASA, sin haz"), ("RASA", "dentro", 20, "RASA, dentro del haz"),
         ("RASA", "dentro", 80, "RASA, dentro del haz, saturado"), ("585MC", "sin", 8, "585MC, sin haz"),
         ("585MC", "sin", 60, "585MC, saturado"))
COLORES = {"cog": (255, 70, 70), "ventana": (0, 255, 0), "gauss": (0, 220, 255)}
BLANCO = (255, 255, 255)
try:
    FUENTE = ImageFont.truetype("arial.ttf", 15)  # la fuente por defecto de Pillow no tiene tildes
except OSError:
    FUENTE = ImageFont.load_default(size=15)


def panel(img: np.ndarray, origen: tuple[float, float], paso: int, centro, semilado: float, puntos, verdad):
    """Ampliación centrada en 'centro'. img[j, i] cubre 'paso' px reales a partir de 'origen'."""
    escala = LADO / (2 * semilado)
    ancho = paso * escala

    def a_panel(p):
        return (p[0] - (centro[0] - semilado)) * escala, (p[1] - (centro[1] - semilado)) * escala

    zona = [img[j, i] for j in range(img.shape[0]) for i in range(img.shape[1])
            if abs(origen[0] + i * paso - centro[0]) <= semilado and abs(origen[1] + j * paso - centro[1]) <= semilado]
    lo, hi = float(np.percentile(img, 5)), float(max(zona))
    lienzo = Image.new("RGB", (LADO, LADO))
    d = ImageDraw.Draw(lienzo)
    for j in range(img.shape[0]):
        for i in range(img.shape[1]):
            # La coordenada de un píxel es su CENTRO: la casilla va de -0.5 a +0.5.
            u, v = a_panel((origen[0] + i * paso - 0.5, origen[1] + j * paso - 0.5))
            if -ancho < u < LADO and -ancho < v < LADO:
                g = int(np.clip((img[j, i] - lo) / max(hi - lo, 1) * 255, 0, 255))
                d.rectangle([u, v, u + ancho, v + ancho], fill=(g, g, g))
    for nombre, p in puntos.items():
        u, v = a_panel(p)
        c, r = COLORES[nombre], 9
        if nombre == "cog":
            d.line([u - r, v - r, u + r, v + r], fill=c, width=3)
            d.line([u - r, v + r, u + r, v - r], fill=c, width=3)
        elif nombre == "ventana":
            d.ellipse([u - r, v - r, u + r, v + r], outline=c, width=3)
        else:
            d.rectangle([u - r - 3, v - r - 3, u + r + 3, v + r + 3], outline=c, width=2)
    if verdad:
        u, v = a_panel(verdad)
        for color, grosor in (((0, 0, 0), 4), (BLANCO, 2)):
            d.line([u - 14, v, u + 14, v], fill=color, width=grosor)
            d.line([u, v - 14, u, v + 14], fill=color, width=grosor)
    return lienzo


def fila(titulo: str, objeto, zoom, texto: list[tuple[str, tuple]]) -> Image.Image:
    hoja = Image.new("RGB", (2 * LADO + 330, LADO + 30), (40, 40, 40))
    hoja.paste(objeto, (0, 30))
    hoja.paste(zoom, (LADO + 10, 30))
    d = ImageDraw.Draw(hoja)
    d.text((6, 6), titulo, fill=BLANCO, font=FUENTE)
    d.text((LADO + 16, 6), "ampliación", fill=BLANCO, font=FUENTE)
    for n, (linea, color) in enumerate(texto):
        d.text((2 * LADO + 24, 40 + 26 * n), linea, fill=color, font=FUENTE)
    return hoja


def dibujar_caso(camara: str, titulo: str, det, r, bruto, verdad) -> Image.Image:
    puntos = r.centroides
    centro = verdad or puntos["ventana"]
    if camara == "RASA":
        _, x0, y0, _ = det.ultima_imagen
        # La imagen sobre la que se calcula el centroide: el fotograma actual, sin haz
        actual = det.limpiar(det.rois[-1][0].astype(np.float32))
        img, origen, paso, lejos, cerca = actual, (x0, y0), 1, 8, 1.5
    else:
        img = det.brutos[-1].astype(np.float32)  # fotograma actual
        img = (img[0::2, 0::2] + img[0::2, 1::2] + img[1::2, 0::2] + img[1::2, 1::2]) / 4  # 2x2 del mosaico
        origen, paso, lejos, cerca = (0.5, 0.5), 2, 45, 2.0
    # Solo el trozo necesario, para no recorrer la imagen entera.
    i0, j0 = (int((centro[k] - origen[k]) / paso - lejos / paso) - 2 for k in (0, 1))
    n = int(2 * lejos / paso) + 5
    trozo = img[j0:j0 + n, i0:i0 + n]
    origen = (origen[0] + i0 * paso, origen[1] + j0 * paso)

    texto = [("Error respecto a la verdad:" if verdad else "Sin verdad. Posición:", BLANCO)]
    for nombre, p in puntos.items():
        dato = f"{math.dist(p, verdad):.3f} px" if verdad else f"({p[0]:.2f}, {p[1]:.2f})"
        texto.append((f"{nombre}:  {dato}", COLORES[nombre]))
    publicado = min(puntos, key=lambda k: math.dist(puntos[k], (r.x, r.y)))
    texto += [(f"publica: {publicado}", BLANCO), (f"saturado: {'sí' if r.saturado else 'no'}", BLANCO),
              (f"ampliación: {2 * cerca:g} px de lado", BLANCO)]
    return fila(titulo, panel(trozo, origen, paso, centro, lejos, puntos, verdad),
                panel(trozo, origen, paso, centro, cerca, puntos, verdad), texto)


def correr(camara: str, det, imagenes):
    """(resultado, bruto) del fotograma FOTOGRAMA."""
    for i, (_, img) in enumerate(imagenes):
        _, r = cc.ejecutar(det, img)
        if i == FOTOGRAMA:
            return r, img
    return None, None


def main() -> None:
    ap = argparse.ArgumentParser(description="Figura de centroides.")
    ap.add_argument("salida", type=Path)
    ap.add_argument("--real", type=Path, help="serie real de la RASA")
    args = ap.parse_args()
    filas = []
    with tempfile.TemporaryDirectory() as temporal:
        for camara, haz, snr, titulo in CASOS:
            carpeta = Path(temporal) / f"{camara}_{haz}_{snr}"
            cc.generar(camara, haz, snr, 1, carpeta)
            s = json.loads((carpeta / "ground_truth.json").read_text(encoding="utf-8"))["frames"][FOTOGRAMA]["satellite"]
            det = cc.detector(camara, "orientado" if camara == "RASA" else "colores")
            r, bruto = correr(camara, det, menu.fotogramas_de(carpeta))
            verdad = (s["x"], s["y"])
            if r is None or not r.centroides or math.dist((r.x, r.y), verdad) > cc.PLAN[camara]["tol"]:
                print(f"{titulo}: no detectado, se omite")
                continue
            filas.append(dibujar_caso(camara, f"{titulo} (sintética, SNR {snr})", det, r, bruto, verdad))
    if args.real:
        det = so.DetectorOrientado(sat.Config(), menu.leer_calientes())
        r, bruto = correr("RASA", det, sat.leer_fotogramas(sat.elegir_serie(args.real)))
        if r is not None and r.centroides and r.medida_nueva:
            filas.append(dibujar_caso("RASA", f"RASA real: {args.real.name}", det, r, bruto, None))
    hoja = Image.new("RGB", (filas[0].width, sum(f.height + 8 for f in filas)), (0, 80, 255))
    y = 0
    for f in filas:
        hoja.paste(f, (0, y))
        y += f.height + 8
    args.salida.parent.mkdir(parents=True, exist_ok=True)
    hoja.save(args.salida)
    print(f"{len(filas)} casos en {args.salida}")


if __name__ == "__main__":
    main()
