"""
PRUEBA (prototipo en Python) - Issue #27.

Ejecuta un detector sobre una o varias series de PNG y guarda una copia de cada fotograma
con las detecciones marcadas. No modifica los originales.

Colores:
  VERDE    elegido como satélite (círculo doble)
  AMARILLO otros candidatos (nuevo: manchas compactas; antiguo: clasificados como estrella)
  ROJO     nuevo: manchas extendidas (haz, trozos de haz...); antiguo: marcados como láser
  AZUL     solo método nuevo: zona en la que busca
  CIAN     solo método nuevo: posición retenida (no medida en este fotograma)

Uso (desde la raíz del repositorio):
  python prototypes/python/prototipo_satelite/marcar_detecciones.py <carpeta> --metodo nuevo
  python prototypes/python/prototipo_satelite/marcar_detecciones.py <carpeta> --metodo antiguo

<carpeta> puede ser una serie o una raíz con muchas series; se replica su estructura en
output/detecciones/<metodo>/.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

from satelite_estatico import Config, DetectorSatelite, leer_png, listar_png

sys.path.append(str(Path(__file__).resolve().parent / "cacota"))

VERDE, AMARILLO, ROJO, AZUL, CIAN = (0, 255, 0), (255, 220, 0), (255, 40, 40), (60, 140, 255), (0, 255, 255)


def camara_de(fotos: list[Path]) -> str:
    """Cámara según la cabecera del .txt de ASICap; si no lo hay, según el ancho."""
    txt = fotos[0].with_name(fotos[0].name + ".txt")
    if txt.is_file():
        return "585MC" if "585" in txt.read_text(errors="replace").splitlines()[0] else "RASA"
    with Image.open(fotos[0]) as im:
        return "585MC" if im.width == 3840 else "RASA"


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
    with Image.open(fotos[0]) as im:
        if im.size != (6248, 4176):
            return f"omitida: el método nuevo necesita 6248x4176 y es {im.width}x{im.height}"
    cfg = Config()
    det = DetectorSatelite(cfg, calientes)
    elegidos = 0
    for ruta in fotos:
        img = leer_png(ruta)
        r = det.procesar(img, ruta.name)
        lz = Lienzo(img, args.realce, args.reducir)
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
        lz.rotulo(f"{ruta.name} | {r.estado} | detecciones={n} | haz={'si' if r.haz_visto else 'no'}")
        lz.im.save(destino / ruta.name, compress_level=3)
    return f"{elegidos}/{len(fotos)} fotogramas con satélite elegido"


def marcar_antiguo(fotos, camara, calientes, args, destino: Path) -> str | None:
    from deteccion_satelite import coord_asociacion, ejecutar_pipeline_secuencia

    resultados = ejecutar_pipeline_secuencia(
        fotos, camara=camara, confirmar=args.confirmar, suavizar_rasa=args.confirmar)
    factor = 2 if camara == "585MC" else 1  # la 585MC se procesa en superpíxeles 2x2
    elegidos = 0
    for ruta, r in zip(fotos, resultados):
        lz = Lienzo(leer_png(ruta), args.realce, args.reducir)
        sat = None
        for c in r.candidatos:
            x, y = coord_asociacion(c)
            x0, y0, x1, y1 = c.bbox_proc
            radio = max(x1 - x0, y1 - y0) * factor / 2 + 8
            if c.clase == "satelite":
                sat = (x, y)
            else:
                lz.circulo(x, y, radio, ROJO if c.clase == "laser" else AMARILLO)
        if sat is not None:  # al final, para que quede por encima
            elegidos += 1
            lz.satelite(*sat, "satelite")
        lz.rotulo(f"{ruta.name} | antiguo | detecciones={len(r.candidatos)}")
        lz.im.save(destino / ruta.name, compress_level=3)
    return f"{elegidos}/{len(fotos)} fotogramas con satélite elegido"


def main() -> None:
    ap = argparse.ArgumentParser(description="Copia las series de PNG con las detecciones marcadas.")
    ap.add_argument("entrada", type=Path, help="serie o carpeta raíz con series")
    ap.add_argument("--metodo", choices=["nuevo", "antiguo"], default="nuevo")
    ap.add_argument("--salida", type=Path, help="por defecto output/detecciones/<metodo>")
    ap.add_argument("--calientes", type=Path, help="mapa de píxeles calientes (método nuevo)")
    ap.add_argument("--confirmar", action="store_true", help="método antiguo: --confirmar --suavizar-rasa")
    ap.add_argument("--realce", action="store_true", help="aumentar el contraste para ver objetos tenues")
    ap.add_argument("--reducir", type=int, default=1, help="guardar a 1/N del tamaño (ficheros más pequeños)")
    args = ap.parse_args()

    entrada = args.entrada.resolve()
    if not entrada.is_dir():
        ap.error(f"no existe la carpeta {args.entrada}")
    salida = (args.salida or Path("output/detecciones") / args.metodo).resolve()
    if salida == entrada or entrada in salida.parents:
        ap.error("la salida no puede estar dentro de la entrada: se pisarían los originales")

    calientes = []
    if args.calientes:
        calientes = [tuple(p) for p in json.loads(args.calientes.read_text(encoding="utf-8"))]

    carpetas = [c for c in [entrada, *sorted(p for p in entrada.rglob("*") if p.is_dir())] if listar_png(c)]
    if not carpetas:
        ap.error("no hay ningún PNG en esa carpeta")
    marcar = marcar_nuevo if args.metodo == "nuevo" else marcar_antiguo
    for carpeta in carpetas:
        relativa = carpeta.relative_to(entrada) if carpeta != entrada else Path(entrada.name)
        destino = salida / relativa
        fotos = listar_png(carpeta)
        destino.mkdir(parents=True, exist_ok=True)
        resumen = marcar(fotos, camara_de(fotos), calientes, args, destino)
        print(f"{relativa}: {resumen}", flush=True)
        if resumen.startswith("omitida"):
            destino.rmdir() if not any(destino.iterdir()) else None
    print(f"Guardado en {salida}")


if __name__ == "__main__":
    main()
