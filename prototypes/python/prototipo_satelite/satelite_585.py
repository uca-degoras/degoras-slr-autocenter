"""
PRUEBA (prototipo en Python) - Issue #27. Detección de satélite en la cámara receptora ASI585MC
(color, mosaico Bayer RGGB).

Idea: el satélite iluminado por el Sol refleja luz BLANCA y el láser es VERDE (532 nm). En cada
píxel se descompone la señal R, G, B en dos luces:

    R = rw*blanco + rl*laser
    G =    blanco +    laser
    B = bw*blanco + bl*laser

(rw, bw) es el color de la luz blanca y (rl, bl) el del láser, ambos relativos al verde. El del láser
se estima en cada fotograma a partir del propio haz (estimar_color_laser). Con tres
ecuaciones y dos incógnitas se resuelve por mínimos cuadrados. Fuera del haz se busca en la
luminancia (R+G+B)/3, que tiene menos ruido; dentro del haz, en el mapa de luz blanca.

Pasos: separar R, G, B -> agrupar 4x4 (1 píxel de trabajo = 8 píxeles reales; con 0.0758"/px la
estrella mide decenas de píxeles) -> mediana de 3 fotogramas -> restar fondo -> descomponer ->
localizar el haz (mapa láser, más las regiones que indique --haz) -> buscar manchas compactas ->
confirmar en 3 fotogramas.

Límites: un satélite en sombra solo devuelve luz láser y aquí no se ve. Los colores por defecto
salen de las series reales del 28/10 (estrellas para el blanco, HY2B para el verde, sin confirmar
que esa fuente sea el láser). La escala y el giro salen de config/calibration.json; el detector
devuelve píxeles y el desvío en arcsec se calcula con satelite_estatico.desvio_mount.

Uso (desde la raíz del repositorio):
  python prototypes/python/prototipo_satelite/satelite_585.py <serie> [--haz X Y RADIO] \
         [--recortes output/585] [--json output/585.json]
"""

from __future__ import annotations

import argparse
import json
import math
from collections import deque
from dataclasses import asdict, dataclass, field, replace
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage

import satelite_estatico as sat

BIN = 4          # agrupación sobre los planos de color (a media resolución)
ESCALA = 2 * BIN  # píxeles reales por píxel de trabajo


@dataclass
class Config585:
    escala_arcsec_px: float = field(default_factory=lambda: sat.calibracion("ASI585MC")[0])
    giro_deg: float = field(default_factory=lambda: sat.calibracion("ASI585MC")[1])
    espejo: bool = field(default_factory=lambda: sat.calibracion("ASI585MC")[2])
    saturacion: float | None = None  # valor de píxel saturado; None: según el formato
    centro_busqueda: tuple[float, float] | None = None  # px reales; None: centro del diafragma de campo
    color_blanco: tuple[float, float] = (1.10, 1.00)  # (R/G, B/G)
    color_laser: tuple[float, float] = (0.10, 0.20)  # si no hay haz o la estimación sale fuera de rango
    estimar_color: bool = True
    rango_color_laser: tuple[float, float] = (-0.02, 0.45)  # estimación admisible
    # Diafragma de campo, en fracciones del ancho/alto (igual que en el generador)
    campo_cx: float = 0.5125
    campo_cy: float = 0.5278
    campo_radio: float = 0.33  # fracción del ancho; algo menor que el real para evitar el borde

    n_mediana: int = 3
    # "mediana": centroide sobre el mapa de la mediana (1/8 de resolución, retraso de 1 fotograma);
    # "actual": sobre el fotograma actual a media resolución;
    # "resta": como "actual", restando antes la mediana de los mosaicos anteriores.
    centroide: str = "actual"
    min_snr_actual: float = 3.0
    celda_fondo: int = 48      # píxeles de trabajo
    k: float = 5.0
    min_area: int = 8
    max_area: int = 1500
    max_lado: int = 60
    max_elongacion: float = 2.5
    min_area_haz: int = 600    # un haz es mucho mayor que un satélite
    k_haz: float = 6.0
    puerta_px: float = 6.0     # píxeles de trabajo
    m_confirmar: int = 3


@dataclass
class Resultado585:
    fotograma: int
    archivo: str
    estado: str = "buscando"
    medida_nueva: bool = False
    x: float | None = None
    y: float | None = None
    snr: float | None = None
    en_haz: bool = False
    haz_visto: bool = False
    haz_xy: tuple[float, float] | None = None
    saturado: bool | None = None
    centroides: dict = field(default_factory=dict)  # por técnica, en píxeles reales; se publica "ventana"
    avisos: list[str] = field(default_factory=list)


def separar_bayer(raw: np.ndarray) -> np.ndarray:
    """RGGB -> array (3, h, w) con R, G, B agrupados. Antes quita píxeles calientes sueltos."""
    r = raw[0::2, 0::2]
    g1, g2 = raw[0::2, 1::2], raw[1::2, 0::2]
    b = raw[1::2, 1::2]
    r, g1, g2, b = (ndimage.median_filter(p, size=3).astype(np.float32) for p in (r, g1, g2, b))

    def agrupar(p: np.ndarray) -> np.ndarray:
        h, w = p.shape[0] // BIN * BIN, p.shape[1] // BIN * BIN
        return p[:h, :w].reshape(h // BIN, BIN, w // BIN, BIN).mean(axis=(1, 3))

    return np.stack([agrupar(r), agrupar((g1 + g2) / 2), agrupar(b)])


def esta_saturado(brutos, x: float, y: float, radio: int, umbral: float = 255, minimo: int = 4) -> bool:
    """Se mira en los mosaicos EN BRUTO. Exige varios píxeles para no contar uno caliente suelto."""
    ix, iy = int(round(x)), int(round(y))
    return any(int((b[max(0, iy - radio):iy + radio + 1, max(0, ix - radio):ix + radio + 1] >= umbral).sum()) >= minimo
               for b in brutos)


def mascara_campo(forma: tuple[int, int], cfg: Config585) -> np.ndarray:
    h, w = forma
    yy, xx = np.mgrid[:h, :w]
    return np.hypot(xx - cfg.campo_cx * w, yy - cfg.campo_cy * h) <= cfg.campo_radio * w


def descomponer(rgb: np.ndarray, cfg: Config585) -> tuple[np.ndarray, np.ndarray]:
    """(3, h, w) sin fondo -> (mapa de luz blanca, mapa de láser), en unidades de verde."""
    (rw, bw), (rl, bl) = cfg.color_blanco, cfg.color_laser
    mezcla = np.array([[rw, rl], [1.0, 1.0], [bw, bl]])
    inversa = np.linalg.pinv(mezcla)
    blanco, laser = np.tensordot(inversa, rgb, axes=1)
    return blanco.astype(np.float32), laser.astype(np.float32)


def ruido(mapa: np.ndarray, donde: np.ndarray) -> float:
    v = mapa[donde]
    return max(float(1.4826 * np.median(np.abs(v - np.median(v)))), 0.15)


def buscar_haz(rgb: np.ndarray, campo: np.ndarray, cfg: Config585) -> tuple[np.ndarray, tuple[float, float] | None]:
    """Región verde grande. El fondo es UN valor por color para no 'comerse' el haz."""
    plano = rgb - np.median(rgb[:, campo], axis=1)[:, None, None]
    _, laser = descomponer(plano.astype(np.float32), cfg)
    suave = ndimage.gaussian_filter(laser, 2.0)
    etiquetas, n = ndimage.label((suave > cfg.k_haz * ruido(suave, campo)) & (suave > 3.0) & campo)
    haz = np.zeros(campo.shape, bool)
    if n == 0:
        return haz, None
    areas = np.bincount(etiquetas.ravel())
    areas[0] = 0
    grandes = np.nonzero(areas >= cfg.min_area_haz)[0]
    if len(grandes) == 0:
        return haz, None
    mayor = etiquetas == grandes[np.argmax(areas[grandes])]
    cy, cx = ndimage.center_of_mass(suave * mayor)
    haz = ndimage.binary_dilation(np.isin(etiquetas, grandes), iterations=4)
    return haz, (float(cx * ESCALA), float(cy * ESCALA))


def sin_haz(rgb: np.ndarray, campo: np.ndarray, cfg: Config585) -> tuple[np.ndarray, None]:
    """Sustituto de buscar_haz que nunca ve haz (método 'luminancia')."""
    return np.zeros(campo.shape, bool), None


def estimar_color_laser(rgb: np.ndarray, haz: np.ndarray, campo: np.ndarray,
                        cfg: Config585) -> tuple[float, float] | None:
    """(R/G, B/G) del láser: pendiente de R y de B frente a G en el haz y su alrededor.

    La ordenada del ajuste absorbe el fondo. Se descartan en cada vuelta los píxeles con luz que
    no es del láser (satélite, estrellas). None si algún color sale fuera de cfg.rango_color_laser.
    """
    zona = ndimage.binary_dilation(haz, iterations=8) & campo
    if zona.sum() < cfg.min_area_haz:
        return None
    suave = [ndimage.gaussian_filter(c.astype(np.float32), 1.0)[zona] for c in rgb]
    g = suave[1]
    pendientes = []
    for v in (suave[0], suave[2]):
        usar = np.ones(v.size, bool)
        for _ in range(4):
            a, b = np.polyfit(g[usar], v[usar], 1)
            resto = v - (a * g + b)
            s = 1.4826 * np.median(np.abs(resto - np.median(resto))) + 1e-3
            usar = (resto < 2.5 * s) & (resto > -4 * s)
        pendientes.append(float(a))
    bajo, alto = cfg.rango_color_laser
    if not all(bajo <= a <= alto for a in pendientes):
        return None
    return max(pendientes[0], 0.0), max(pendientes[1], 0.0)


def centroide_actual(raw: np.ndarray, x: float, y: float, radio: int, en_haz: bool, cfg: Config585,
                     previos: list[np.ndarray] | None = None) -> tuple[dict, float]:
    """Centroides en el fotograma actual a media resolución, en una ventana alrededor de (x, y).

    radio y las coordenadas van en píxeles reales. Devuelve ({técnica: (x, y)}, SNR de la cima).
    """
    lado = max(2 * radio, 64) // 2 * 2
    xa = max(0, int(round(x)) - lado) // 2 * 2
    ya = max(0, int(round(y)) - lado) // 2 * 2
    v = raw[ya:ya + 2 * lado, xa:xa + 2 * lado].astype(np.float32)
    if previos:
        v = v - np.median(np.stack([p[ya:ya + 2 * lado, xa:xa + 2 * lado] for p in previos]), axis=0)
    h, w = v.shape[0] // 2 * 2, v.shape[1] // 2 * 2
    r = v[0:h:2, 0:w:2].astype(np.float32)
    g = (v[0:h:2, 1:w:2].astype(np.float32) + v[1:h:2, 0:w:2]) / 2
    b = v[1:h:2, 1:w:2].astype(np.float32)
    rgb = np.stack([ndimage.median_filter(p, size=3) for p in (r, g, b)])
    # Fondo: mediana del borde exterior de la ventana (un valor por color)
    yy, xx = np.mgrid[:rgb.shape[1], :rgb.shape[2]]
    cx, cy = (x - xa) / 2 - 0.25, (y - ya) / 2 - 0.25
    fuera = np.hypot(xx - cx, yy - cy) > 0.75 * lado
    if not fuera.any():
        fuera = np.ones_like(fuera)
    rgb = rgb - np.median(rgb[:, fuera], axis=1)[:, None, None]
    mapa = descomponer(rgb, cfg)[0] if en_haz else rgb.mean(axis=0).astype(np.float32)
    if en_haz:
        mapa = mapa - np.median(mapa[fuera])
    mapa = ndimage.gaussian_filter(mapa, 1.0)
    rm = max(4, radio // 2)
    cog = sat.centroide_cog(mapa, cx, cy, rm)
    tecnicas = {"cog": cog, "ventana": sat.centroide_ventana(mapa, *cog, sigma=max(2.0, rm / 2)),
                "gauss": sat.centroide_gauss(mapa, *cog, radio=rm)}
    ix, iy = int(round(tecnicas["cog"][0])), int(round(tecnicas["cog"][1]))
    cima = mapa[max(0, iy - 2):iy + 3, max(0, ix - 2):ix + 3]
    snr = float(cima.max()) / ruido(mapa, fuera) if cima.size else 0.0
    # Centro del píxel de media resolución -> píxeles reales (cada uno cubre 2x2)
    return {k: (xa + 2 * u + 0.5, ya + 2 * v_ + 0.5) for k, (u, v_) in tecnicas.items()}, snr


class Detector585:
    """Procesa los fotogramas en orden. Causal."""

    def __init__(self, cfg: Config585 | None = None, regiones_haz: list[tuple[float, float, float]] | None = None,
                 localizar_haz=None):
        self.cfg = cfg or Config585()
        self.localizar_haz = localizar_haz or buscar_haz
        self.regiones = regiones_haz or []  # (x, y, radio) en píxeles reales
        self.planos: deque = deque(maxlen=self.cfg.n_mediana)
        self.brutos: deque = deque(maxlen=self.cfg.n_mediana)
        self.posicion: tuple[float, float] | None = None
        self.aciertos = 0
        self.n = 0
        self.publicada: tuple[float, float] | None = None
        self.ultima = None

    def procesar(self, raw: np.ndarray, archivo: str = "") -> Resultado585:
        cfg = self.cfg
        res = Resultado585(fotograma=self.n, archivo=archivo)
        self.n += 1
        self.planos.append(separar_bayer(raw))
        self.brutos.append(raw)
        if len(self.planos) < cfg.n_mediana:
            return res

        rgb = np.median(np.stack(self.planos), axis=0).astype(np.float32)
        campo = mascara_campo(rgb.shape[1:], cfg)

        haz, centro_haz = self.localizar_haz(rgb, campo, cfg)
        res.haz_visto, res.haz_xy = centro_haz is not None, centro_haz
        if cfg.estimar_color and centro_haz is not None:
            estimado = estimar_color_laser(rgb, haz, campo, cfg)
            if estimado is not None:
                cfg = replace(cfg, color_laser=estimado)  # solo para este fotograma
        self.color_laser = cfg.color_laser
        yy, xx = np.mgrid[:rgb.shape[1], :rgb.shape[2]]
        for x, y, r in self.regiones:
            haz |= np.hypot(xx - x / ESCALA, yy - y / ESCALA) <= r / ESCALA
        haz &= campo

        sin_fondo = np.empty_like(rgb)
        for i in range(3):
            plano = np.where(campo, rgb[i], np.median(rgb[i][campo])).astype(np.float32)
            fondo, _ = sat.fondo_y_ruido(plano, cfg.celda_fondo)
            sin_fondo[i] = plano - fondo
        blanco, _ = descomponer(sin_fondo, cfg)
        lum = sin_fondo.mean(axis=0)

        # Cada mapa en unidades de su propio ruido. Dentro del haz se quita además la media
        # local, por si el color del láser supuesto deja un resto suave.
        z = lum / ruido(lum, campo & ~haz if (campo & ~haz).any() else campo)
        if haz.any():
            alto = blanco - ndimage.uniform_filter(blanco, 41)
            z = np.where(haz, alto / ruido(alto, haz), z)
        z = np.where(campo, z, 0.0).astype(np.float32)

        cfg_det = sat.Config(tam_celda=cfg.celda_fondo, k=cfg.k, min_area=cfg.min_area)
        compactos = [c for c in sat.detectar(z, cfg_det, fondo=np.zeros_like(z))
                     if c.area <= cfg.max_area and c.elongacion <= cfg.max_elongacion
                     and max(c.ancho, c.alto) <= cfg.max_lado]
        self.ultima = (rgb, haz, compactos)

        if self.posicion is not None:
            cerca = [c for c in compactos if math.dist((c.x, c.y), self.posicion) <= cfg.puerta_px]
            elegido = min(cerca, key=lambda c: math.dist((c.x, c.y), self.posicion), default=None)
        else:
            centro = (cfg.campo_cx * z.shape[1], cfg.campo_cy * z.shape[0])
            if cfg.centro_busqueda is not None:
                centro = (cfg.centro_busqueda[0] / ESCALA, cfg.centro_busqueda[1] / ESCALA)
            elegido = min(compactos, key=lambda c: math.dist((c.x, c.y), centro), default=None)
        if elegido is None:
            self.posicion, self.aciertos, self.publicada = None, 0, None
            return res

        self.posicion = (elegido.x, elegido.y)
        self.aciertos += 1
        radio = max(4, int(math.ceil(0.6 * max(elegido.ancho, elegido.alto))))
        cx, cy = sat.centroide_cog(z, elegido.x, elegido.y, radio)
        tecnicas = {"cog": (cx, cy),
                    "ventana": sat.centroide_ventana(z, cx, cy, sigma=max(1.0, radio / 4)),
                    "gauss": sat.centroide_gauss(z, cx, cy, radio=max(4, radio))}
        # Centro del píxel de trabajo -> píxeles reales
        res.centroides = {k: (u * ESCALA + (ESCALA - 1) / 2, v * ESCALA + (ESCALA - 1) / 2)
                          for k, (u, v) in tecnicas.items()}
        res.estado = "siguiendo" if self.aciertos >= cfg.m_confirmar else "confirmando"
        res.en_haz = bool(haz[int(round(elegido.y)), int(round(elegido.x))])
        res.snr = elegido.snr
        dudoso = False
        if cfg.centroide != "mediana":
            estimada = res.centroides["ventana"]
            res.centroides, snr_actual = centroide_actual(
                raw, *estimada, radio * ESCALA, res.en_haz, cfg,
                list(self.brutos)[:-1] if cfg.centroide == "resta" else None)
            dudoso = (snr_actual < cfg.min_snr_actual
                      or math.dist(res.centroides["ventana"], estimada) > max(cfg.puerta_px * ESCALA, radio * ESCALA))
        if dudoso:
            res.avisos.append("centroide_dudoso: sin señal en el fotograma actual o lejos de la detección")
            res.x, res.y = self.publicada or estimada
        else:
            res.medida_nueva = True
            res.x, res.y = self.publicada = res.centroides["ventana"]
        res.saturado = esta_saturado(self.brutos, res.x, res.y, radio * ESCALA // 2,
                                     sat.umbral_saturacion(raw, cfg.saturacion))
        return res


def guardar_vista(det: Detector585, res: Resultado585, destino: Path, zoom: int = 3) -> None:
    """Imagen en color para revisar: verde = elegido, amarillo = otros, cian = borde del haz."""
    if det.ultima is None:
        return
    rgb, haz, compactos = det.ultima
    img = np.moveaxis(rgb, 0, -1)
    lo, hi = np.percentile(img, 1), max(np.percentile(img, 99.7), np.percentile(img, 1) + 20)
    img = np.clip((img - lo) / (hi - lo) * 255, 0, 255).astype(np.uint8)
    img[haz & ~ndimage.binary_erosion(haz, iterations=1)] = (0, 255, 255)
    im = Image.fromarray(img).resize((img.shape[1] * zoom, img.shape[0] * zoom), Image.NEAREST)
    dibujo = ImageDraw.Draw(im)

    def circulo(x, y, color, r):
        dibujo.ellipse([(x - r) * zoom, (y - r) * zoom, (x + r) * zoom, (y + r) * zoom], outline=color, width=2)

    for c in compactos:
        circulo(c.x, c.y, (255, 220, 0), max(c.ancho, c.alto) / 2 + 3)
    if res.x is not None:
        circulo(res.x / ESCALA, res.y / ESCALA, (0, 255, 0), 14)
    im.save(destino)


def main() -> None:
    ap = argparse.ArgumentParser(description="Detección de satélite en la ASI585MC (RGGB).")
    ap.add_argument("serie", type=Path)
    ap.add_argument("--haz", type=float, nargs=3, action="append", metavar=("X", "Y", "RADIO"),
                    help="región que se sabe que está bajo el haz (px reales); se puede repetir")
    ap.add_argument("--color-laser", type=float, nargs=2, metavar=("RG", "BG"))
    ap.add_argument("--color-blanco", type=float, nargs=2, metavar=("RG", "BG"))
    ap.add_argument("--json", type=Path)
    ap.add_argument("--centro", type=float, nargs=2, metavar=("X", "Y"), help="centro de búsqueda (px)")
    ap.add_argument("--saturacion", type=float, help="valor de píxel saturado (por defecto, según formato)")
    ap.add_argument("--recortes", type=Path, help="carpeta donde guardar la vista del último fotograma")
    args = ap.parse_args()

    cfg = Config585(saturacion=args.saturacion)
    if args.centro:
        cfg.centro_busqueda = tuple(args.centro)
    if args.color_laser:
        cfg.color_laser, cfg.estimar_color = tuple(args.color_laser), False
    if args.color_blanco:
        cfg.color_blanco = tuple(args.color_blanco)
    det = Detector585(cfg, [tuple(r) for r in args.haz or []])
    resultados = []
    for nombre_foto, img in sat.leer_fotogramas(sat.elegir_serie(args.serie)):
        r = det.procesar(img, nombre_foto)
        resultados.append(r)
        pos = "-"
        if r.x is not None:
            d_az, d_el = sat.desvio_mount(r.x, r.y, img.shape[1], img.shape[0], cfg)
            pos = (f"({r.x:7.1f},{r.y:7.1f}) dAz={d_az:+6.1f}\" dEl={d_el:+6.1f}\" "
                   f"snr={r.snr:5.1f} en_haz={r.en_haz} sat={r.saturado}")
        hz = "-" if r.haz_xy is None else "({:.0f},{:.0f})".format(*r.haz_xy)
        print(f"f{r.fotograma:03d} {r.estado:11s} {pos} haz={hz}")
    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps([asdict(r) for r in resultados], indent=1), encoding="utf-8")
    if args.recortes and resultados:
        args.recortes.mkdir(parents=True, exist_ok=True)
        guardar_vista(det, resultados[-1], args.recortes / f"{args.serie.parent.name}_{args.serie.name}.png")


if __name__ == "__main__":
    main()
