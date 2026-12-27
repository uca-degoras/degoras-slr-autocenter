"""
PRUEBA (prototipo en Python) - Issue #27.

Ejecuta satelite_estatico.py sobre una o varias series (PNG, FIT o AVI) y guarda una copia de
los fotogramas con las detecciones marcadas. No modifica los originales.

Colores:
  VERDE    elegido como satélite (círculo doble)
  AMARILLO otros candidatos (manchas compactas)
  ROJO     manchas extendidas (haz, trozos de haz...)
  AZUL     zona en la que busca
  CIAN     posición retenida (no medida en este fotograma)

Uso (desde la raíz del repositorio):
  python prototypes/python/prototipo_satelite/marcar_detecciones.py <carpeta>

<carpeta> puede ser una serie o una raíz con muchas series; se replica su estructura en
output/detecciones/.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

from satelite_estatico import Config, DetectorSatelite, leer_fotogramas, leer_imagen, listar_series, primero_y_ultimo

VERDE, AMARILLO, ROJO, AZUL, CIAN = (0, 255, 0), (255, 220, 0), (255, 40, 40), (60, 140, 255), (0, 255, 255)


def camara_de(fotos: list[Path]) -> str:
    """Cámara según la cabecera del .txt de ASICap; si no lo hay, según el ancho."""
    txt = fotos[0].with_name(fotos[0].name + ".txt")
    if txt.is_file():
        return "585MC" if "585" in txt.read_text(errors="replace").splitlines()[0] else "RASA"
    return "585MC" if primero_y_ultimo(fotos)[0].shape[1] == 3840 else "RASA"


def salida_de(nombre: str) -> str:
    """Los PNG conservan su nombre; FIT y fotogramas de vídeo se guardan como PNG."""
    return nombre if nombre.lower().endswith(".png") else f"{Path(nombre).stem}.png"


def fotogramas_a_marcar(fotos: list[Path]):
    """(nombre, imagen, guardar). De los vídeos solo se guarda 1 imagen de cada 10."""
    cada = 10 if fotos[0].suffix.lower() == ".avi" else 1
    for i, (nombre, img) in enumerate(leer_fotogramas(fotos)):
        yield nombre, img, i % cada == 0


def a_8_bits(img: np.ndarray) -> np.ndarray:
    return img if img.dtype == np.uint8 else np.clip(img, 0, 255).astype(np.uint8)


class Lienzo:
    """Copia en color del fotograma sobre la que dibujar, en coordenadas originales."""

    def __init__(self, img: np.ndarray, realce: bool, reducir: int):
        if realce:
            lo, hi = np.percentile(img[::8, ::8], (1, 99.5))
            img = np.clip((img.astype(np.float32) - lo) * 255 / max(hi - lo, 1), 0, 255).astype(np.uint8)
        im = Image.fromarray(img).convert("RGB")
        self.im = im.reduce(reducir) if reducir > 1 else im
        self.f = 1 / reducir
        self.d = ImageDraw.Draw(self.im)
        self.grosor = max(1, round(self.im.width / 2000))
        self.fuente = ImageFont.load_default(size=max(14, self.im.width // 100))

    def circulo(self, x: float, y: float, radio: float, color) -> None:
        u, v, r = x * self.f, y * self.f, max(radio * self.f, 6)
        self.d.ellipse([u - r, v - r, u + r, v + r], outline=color, width=self.grosor)

    def satelite(self, x: float, y: float, texto: str) -> None:
        self.circulo(x, y, 30, VERDE)
        self.circulo(x, y, 45, VERDE)
        self.d.text(((x + 50) * self.f, (y - 20) * self.f), texto, fill=VERDE, font=self.fuente)

    def rectangulo(self, x0, y0, x1, y1, color) -> None:
        self.d.rectangle([x0 * self.f, y0 * self.f, x1 * self.f, y1 * self.f], outline=color, width=self.grosor)

    def rotulo(self, texto: str) -> None:
        self.d.text((10, 10), texto, fill=(255, 255, 255), font=self.fuente, stroke_width=2, stroke_fill=(0, 0, 0))


def marcar_nuevo(fotos, camara, calientes, args, destino: Path) -> str | None:
    if camara != "RASA":
        return "omitida: el método nuevo no admite la 585MC"
    alto, ancho = primero_y_ultimo(fotos)[0].shape
    if (ancho, alto) != (6248, 4176):
        return f"omitida: el método nuevo necesita 6248x4176 y es {ancho}x{alto}"
    cfg = Config()
    det = DetectorSatelite(cfg, calientes)
    elegidos = total = 0
    for nombre, img, guardar in fotogramas_a_marcar(fotos):
        r = det.procesar(img, nombre)
        total += 1
        lz = Lienzo(a_8_bits(img), args.realce, args.reducir)
        cx, cy = cfg.centro_busqueda
        s = cfg.semilado_roi
        lz.rectangulo(cx - s, cy - s, cx + s, cy + s, AZUL)
        n = 0
        if det.ultima_imagen is not None:
            componentes = det.ultima_imagen[3]
            n = len(componentes)
            for c in componentes:
                radio = max(c.ancho, c.alto) / 2 + 8
                lz.circulo(c.x, c.y, radio, AMARILLO if c.clase == "compacto" else ROJO)
        if r.x is not None and r.medida_nueva:
            elegidos += 1
            lz.satelite(r.x, r.y, f"{r.estado} snr={r.snr:.1f}")
        elif r.x is not None:
            lz.circulo(r.x, r.y, 45, CIAN)
        lz.rotulo(f"{nombre} | {r.estado} | detecciones={n} | haz={'si' if r.haz_visto else 'no'}")
        if guardar:
            lz.im.save(destino / salida_de(nombre), compress_level=3)
    return f"{elegidos}/{total} fotogramas con satélite elegido"


def main() -> None:
    ap = argparse.ArgumentParser(description="Copia las series (PNG, FIT o AVI) con las detecciones marcadas.")
    ap.add_argument("entrada", type=Path, help="serie o carpeta raíz con series")
    ap.add_argument("--salida", type=Path, help="por defecto output/detecciones")
    ap.add_argument("--calientes", type=Path, help="mapa de píxeles calientes (método nuevo)")
    ap.add_argument("--realce", action="store_true", help="aumentar el contraste para ver objetos tenues")
    ap.add_argument("--reducir", type=int, default=1, help="guardar a 1/N del tamaño (ficheros más pequeños)")
    args = ap.parse_args()

    entrada = args.entrada.resolve()
    if not entrada.is_dir():
        ap.error(f"no existe la carpeta {args.entrada}")
    salida = (args.salida or Path("output/detecciones")).resolve()
    if salida == entrada or entrada in salida.parents:
        ap.error("la salida no puede estar dentro de la entrada: se pisarían los originales")

    calientes = []
    if args.calientes:
        calientes = [tuple(p) for p in json.loads(args.calientes.read_text(encoding="utf-8"))]

    carpetas = [c for c in [entrada, *sorted(p for p in entrada.rglob("*") if p.is_dir())] if listar_series(c)]
    if not carpetas:
        ap.error("no hay ningún PNG, FIT ni AVI en esa carpeta")
    marcar = marcar_nuevo
    for carpeta in carpetas:
        relativa = carpeta.relative_to(entrada) if carpeta != entrada else Path(entrada.name)
        for fotos in listar_series(carpeta):
            es_video = fotos[0].suffix.lower() == ".avi"
            destino = salida / relativa / fotos[0].stem if es_video else salida / relativa
            destino.mkdir(parents=True, exist_ok=True)
            resumen = marcar(fotos, camara_de(fotos), calientes, args, destino)
            print(f"{destino.relative_to(salida)} ({fotos[0].suffix[1:]}): {resumen}", flush=True)
            if resumen.startswith("omitida") and not any(destino.iterdir()):
                destino.rmdir()
    print(f"Guardado en {salida}")


if __name__ == "__main__":
    main()
