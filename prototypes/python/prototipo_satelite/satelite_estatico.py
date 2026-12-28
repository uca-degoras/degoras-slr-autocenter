"""
PRUEBA (prototipo en Python, no es código del producto) - Issue #27 / Plan #14.
Explicación detallada, etapa por etapa: satelite_estatico.md (en esta carpeta).

Detector de satélite para la RASA basado en que LA MONTURA SIGUE AL SATÉLITE:
el objetivo está casi quieto en el sensor y las estrellas se desplazan.

Uso (desde la raíz del repositorio):
  python prototypes/python/prototipo_satelite/satelite_estatico.py mapa <CapObj> --salida output/calientes_rasa.json
  python prototypes/python/prototipo_satelite/satelite_estatico.py detectar <serie> --calientes output/calientes_rasa.json --recortes output/recortes

Requisitos: numpy, scipy, pillow
"""

from __future__ import annotations

import argparse
import json
import math
import sys
import time
from collections import deque
from dataclasses import asdict, dataclass, field, replace
from functools import lru_cache
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage
from scipy.optimize import least_squares


# ==============================================================================
# Configuración
# ==============================================================================

CALIBRACION = Path(__file__).resolve().parents[3] / "config" / "calibration.json"


@lru_cache
def calibracion(camara: str) -> tuple[float, float, bool]:
    """(escala en arcsec/px, giro en grados, espejo) de una cámara de config/calibration.json."""
    c = json.loads(CALIBRACION.read_text(encoding="utf-8"))["cameras"][camara]
    return c["arcsec_per_px"]["value"], c["roll_deg"]["value"], c["mirrored"]


@dataclass
class Config:
    # Calibración de la RASA, leída de config/calibration.json
    escala_arcsec_px: float = field(default_factory=lambda: calibracion("ASI2600MM")[0])
    giro_deg: float = field(default_factory=lambda: calibracion("ASI2600MM")[1])
    espejo: bool = field(default_factory=lambda: calibracion("ASI2600MM")[2])

    # Valor a partir del cual un píxel en bruto está saturado. None: según el formato de la imagen.
    saturacion: float | None = None

    # Zona de búsqueda. centro_busqueda es una estimación nuestra: donde aparecen los objetos
    # seguidos en las series reales del 28/10. NO es la referencia del desvío (esa es el centro
    # del sensor).
    centro_busqueda: tuple[float, float] = (3060.0, 2110.0)
    semilado_roi: int = 500
    radio_busqueda: float = 250.0

    # Imagen de objetivo quieto
    n_mediana: int = 5
    min_fotogramas: int = 3

    # Detección
    tam_celda: int = 128
    sigma_suavizado: float = 1.0
    k: float = 5.0
    min_area: int = 4

    # Qué se considera compacto (posible satélite). Las manchas pequeñas admiten más
    # elongación (la forma de pocos píxeles es ruidosa); las grandes, como un objetivo
    # saturado, tienen que ser redondas.
    area_pequena: int = 200
    max_area_compacto: int = 12000
    max_elongacion_pequena: float = 2.5
    max_elongacion_grande: float = 1.5
    max_lado_compacto: int = 150
    # Haz láser: se busca aparte, a media resolución y con celdas de fondo grandes,
    # porque las celdas pequeñas se "comen" el haz como si fuera fondo.
    tam_celda_haz: int = 128  # en píxeles de media resolución (256 reales)
    min_area_haz: int = 3000
    min_largo_haz: int = 150
    puerta_punta_px: float = 15.0  # al adquirir, un compacto a esta distancia de la punta del haz tiene preferencia
    min_elongacion_haz: float = 2.0

    # Dónde se mide el centroide (la detección va siempre sobre la mediana):
    #   "mediana": sobre la mediana temporal (posición de hace ~(n_mediana-1)/2 fotogramas)
    #   "actual":  sobre el fotograma actual, restando el fondo espacial
    #   "resta":   sobre el fotograma actual menos la mediana de los anteriores
    centroide: str = "actual"
    # Con el fotograma actual no se publica medida si no hay señal o se aleja de la detección.
    min_snr_actual: float = 3.0
    max_salto_actual_px: float = 6.0
    # Dentro del haz, quitarlo deja restos que arrastran el centroide: se exige más.
    max_salto_en_haz_px: float = 3.0

    # Seguimiento temporal
    puerta_px: float = 8.0
    m_confirmar: int = 3
    n_perdida: int = 5

    # Movimiento del campo estelar
    min_desplazamiento_campo: float = 3.0
    # Maniobra: el desplazamiento del campo cambia de golpe respecto a lo habitual.
    salto_campo_px: float = 10.0
    salto_campo_rel: float = 0.25

    # Píxeles calientes
    umbral_caliente: float = 25.0
    max_area_caliente: int = 20
    min_objetivos_caliente: int = 3


@dataclass
class Componente:
    """Mancha conexa por encima del umbral. Coordenadas en píxeles del fotograma completo."""

    x: float
    y: float
    x_pico: int
    y_pico: int
    area: int
    ancho: int
    alto: int
    elongacion: float
    flujo: float
    snr: float
    clase: str = "extendido"  # "compacto" | "extendido" (el haz se devuelve aparte)


@dataclass
class Resultado:
    fotograma: int
    archivo: str
    estado: str  # buscando | confirmando | siguiendo | perdido | inestable
    medida_nueva: bool = False
    x: float | None = None
    y: float | None = None
    snr: float | None = None
    saturado: bool | None = None
    centroides: dict = field(default_factory=dict)
    haz_visto: bool = False
    desplazamiento_campo: tuple[float, float] | None = None
    avisos: list[str] = field(default_factory=list)
    tiempos_ms: dict = field(default_factory=dict)


# ==============================================================================
# Etapa 0 - Lectura
# ==============================================================================

def leer_png(ruta: Path) -> np.ndarray:
    with Image.open(ruta) as im:
        arr = np.array(im)
    if arr.ndim == 3:
        arr = arr[:, :, 0]
    return arr


def listar_png(carpeta: Path) -> list[Path]:
    return sorted(p for p in carpeta.iterdir() if p.suffix.lower() == ".png")


def listar_series(carpeta: Path) -> list[list[Path]]:
    """Series de una carpeta: sus PNG juntos, sus FIT juntos y cada AVI por separado."""
    ficheros = sorted(p for p in carpeta.iterdir() if p.is_file())
    series = [[p for p in ficheros if p.suffix.lower() in ext] for ext in ((".png",), (".fit", ".fits"))]
    series += [[p] for p in ficheros if p.suffix.lower() == ".avi"]
    return [s for s in series if s]


def elegir_serie(ruta: Path) -> list[Path]:
    """Ficheros a procesar de una ruta: un fichero suelto o la primera serie de una carpeta."""
    if ruta.is_file():
        return [ruta]
    series = listar_series(ruta)
    if not series:
        return []
    for otra in series[1:]:
        print(f"Aviso: no se procesa {otra[0].name} ({len(otra)} ficheros); pásalo como ruta.", file=sys.stderr)
    return series[0]


def leer_imagen(ruta: Path) -> np.ndarray:
    """PNG o FIT como imagen 2D en escala 0-255."""
    if ruta.suffix.lower() == ".png":
        return leer_png(ruta)
    from astropy.io import fits

    return fits.getdata(ruta).astype(np.float32) / 256.0  # los FIT son de 16 bits


def leer_fotogramas(rutas: list[Path]):
    """(nombre, imagen) de una serie de PNG o FIT, o de vídeos AVI."""
    for ruta in rutas:
        if ruta.suffix.lower() != ".avi":
            yield ruta.name, leer_imagen(ruta)
            continue
        import cv2

        video = cv2.VideoCapture(str(ruta))
        i = 0
        while True:
            ok, img = video.read()
            if not ok:
                break
            yield f"{ruta.stem}_f{i:05d}", img[:, :, 0] if img.ndim == 3 else img
            i += 1
        video.release()


def primero_y_ultimo(rutas: list[Path]) -> list[np.ndarray]:
    """Primer y último fotograma de una serie, sin leer el vídeo entero."""
    if rutas[0].suffix.lower() != ".avi":
        return [leer_imagen(rutas[0]), leer_imagen(rutas[-1])]
    import cv2

    video = cv2.VideoCapture(str(rutas[0]))
    total = int(video.get(cv2.CAP_PROP_FRAME_COUNT))
    imagenes = []
    for i in (0, max(0, total - 2)):
        video.set(cv2.CAP_PROP_POS_FRAMES, i)
        ok, img = video.read()
        if ok:
            imagenes.append(img[:, :, 0] if img.ndim == 3 else img)
    video.release()
    return imagenes


#Me quedo con un 1000x1000 suponiendo que el satelite esta mas o menos centrado
def recortar_roi(img: np.ndarray, cfg: Config) -> tuple[np.ndarray, int, int]:
    """Devuelve (recorte, x0, y0): x_completa = x_recorte + x0."""
    h, w = img.shape
    cx, cy = (int(round(v)) for v in cfg.centro_busqueda)
    x0, y0 = max(0, cx - cfg.semilado_roi), max(0, cy - cfg.semilado_roi)
    x1, y1 = min(w, cx + cfg.semilado_roi), min(h, cy + cfg.semilado_roi)
    return img[y0:y1, x0:x1], x0, y0


# ==============================================================================
# Etapa 1 - Píxeles calientes
# ==============================================================================

def picos_aislados(img: np.ndarray, cfg: Config) -> set[tuple[int, int]]:
    """Píxeles (x, y) que sobresalen de su vecindad 7x7 y forman grupos pequeños."""
    exceso = img.astype(np.float32) - ndimage.median_filter(img, size=7).astype(np.float32)
    etiquetas, _ = ndimage.label(exceso > cfg.umbral_caliente, structure=np.ones((3, 3)))
    areas = np.bincount(etiquetas.ravel())
    pequenas = areas <= cfg.max_area_caliente
    pequenas[0] = False
    ys, xs = np.nonzero(pequenas[etiquetas])
    return set(zip(xs.tolist(), ys.tolist()))


def construir_mapa_calientes(raiz: Path, cfg: Config,
                             extra: dict[str, list[list[Path]]] | None = None) -> list[tuple[int, int]]:
    """Un píxel es caliente si brilla en el mismo sitio en >= N OBJETIVOS distintos.

    raiz es la carpeta de la cámara: raiz/<objetivo>/<sesión>/ con PNG, FIT o AVI. 'extra'
    añade series que están fuera de ese árbol, como {objetivo: [ficheros de cada serie]}.
    Se cuenta por objetivo y no por serie porque dos series de la misma estrella comparten
    campo estelar.
    """
    por_objetivo: dict[str, list[list[Path]]] = {}
    for objetivo in sorted(p for p in raiz.iterdir() if p.is_dir()):
        for sesion in sorted(p for p in objetivo.iterdir() if p.is_dir()):
            por_objetivo.setdefault(objetivo.name, []).extend(listar_series(sesion))
    for nombre, series in (extra or {}).items():
        por_objetivo.setdefault(nombre, []).extend(series)

    votos: dict[tuple[int, int], int] = {}
    for series in por_objetivo.values():
        del_objetivo: set[tuple[int, int]] = set()
        for serie in series:
            # Caliente dentro de la serie = presente en el primer y en el último fotograma.
            picos = []
            for img in primero_y_ultimo(serie):
                roi, x0, y0 = recortar_roi(img, cfg)
                picos.append({(x + x0, y + y0) for x, y in picos_aislados(roi, cfg)})
            if len(picos) == 2:
                del_objetivo |= picos[0] & picos[1]
        for p in del_objetivo:
            votos[p] = votos.get(p, 0) + 1
    return sorted(p for p, n in votos.items() if n >= cfg.min_objetivos_caliente)


def corregir_calientes(roi: np.ndarray, x0: int, y0: int, calientes: list[tuple[int, int]]) -> np.ndarray:
    """Sustituye cada píxel caliente por la mediana de sus vecinos 5x5."""
    if not calientes:
        return roi
    out = roi.copy()
    h, w = roi.shape
    for x, y in calientes:
        i, j = y - y0, x - x0
        if 0 <= i < h and 0 <= j < w:
            out[i, j] = np.median(roi[max(0, i - 2):i + 3, max(0, j - 2):j + 3])
    return out


# ==============================================================================
# Etapa 2 - Imagen de objetivo quieto
# ==============================================================================

def mediana_temporal(rois: list[np.ndarray]) -> np.ndarray:
    return np.median(np.stack(rois), axis=0).astype(np.float32)


# ==============================================================================
# Etapa 3 - Fondo, ruido y detección
# ==============================================================================

def fondo_y_ruido(img: np.ndarray, celda: int) -> tuple[np.ndarray, np.ndarray]:
    """Mediana y sigma (1.4826*MAD) por celdas, interpoladas bilinealmente."""
    h, w = img.shape
    ny, nx = max(1, h // celda), max(1, w // celda)
    bordes_y = np.linspace(0, h, ny + 1).astype(int)
    bordes_x = np.linspace(0, w, nx + 1).astype(int)
    fondo = np.empty((ny, nx), np.float32)
    sigma = np.empty((ny, nx), np.float32)
    for i in range(ny):
        for j in range(nx):
            bloque = img[bordes_y[i]:bordes_y[i + 1], bordes_x[j]:bordes_x[j + 1]]
            med = np.median(bloque)
            fondo[i, j] = med
            sigma[i, j] = 1.4826 * np.median(np.abs(bloque - med))

    def ampliar(m: np.ndarray) -> np.ndarray:
        return ndimage.zoom(m, (h / ny, w / nx), order=1, mode="nearest", grid_mode=True)

    return ampliar(fondo), ampliar(sigma)


def detectar(img: np.ndarray, cfg: Config, x0: int = 0, y0: int = 0,
             fondo: np.ndarray | None = None) -> list[Componente]:
    """Resta el fondo, suaviza, umbraliza a k*sigma y mide cada mancha conexa."""
    if fondo is None:
        fondo, _ = fondo_y_ruido(img, cfg.tam_celda)
    resta = img - fondo
    suave = ndimage.gaussian_filter(resta, cfg.sigma_suavizado)
    # El ruido se mide sobre la imagen YA suavizada: es la que se compara con el umbral.
    _, sigma = fondo_y_ruido(suave, cfg.tam_celda)
    sigma = np.maximum(sigma, 0.5)

    etiquetas, n = ndimage.label(suave > cfg.k * sigma, structure=np.ones((3, 3)))
    componentes: list[Componente] = []
    for i, corte in enumerate(ndimage.find_objects(etiquetas), start=1):
        if corte is None:
            continue
        mascara = etiquetas[corte] == i
        area = int(mascara.sum())
        if area < cfg.min_area:
            continue
        ys, xs = np.nonzero(mascara)
        ys, xs = ys + corte[0].start, xs + corte[1].start
        pesos = np.maximum(resta[ys, xs], 0.0).astype(np.float64)
        total = pesos.sum()
        if total <= 0:
            continue
        cx, cy = (pesos * xs).sum() / total, (pesos * ys).sum() / total
        # Elongación por momentos de segundo orden. El 1/12 es la varianza de un píxel
        # y evita divisiones por cero en manchas de una sola fila.
        mxx = (pesos * (xs - cx) ** 2).sum() / total + 1 / 12
        myy = (pesos * (ys - cy) ** 2).sum() / total + 1 / 12
        mxy = (pesos * (xs - cx) * (ys - cy)).sum() / total
        media, dif = (mxx + myy) / 2, math.hypot((mxx - myy) / 2, mxy)
        elong = math.sqrt((media + dif) / max(media - dif, 1 / 12))
        ip = int(np.argmax(resta[ys, xs]))
        componentes.append(Componente(
            x=float(cx + x0), y=float(cy + y0),
            x_pico=int(xs[ip] + x0), y_pico=int(ys[ip] + y0),
            area=area,
            ancho=corte[1].stop - corte[1].start,
            alto=corte[0].stop - corte[0].start,
            elongacion=float(elong),
            flujo=float(total),
            snr=float(suave[ys, xs].max() / sigma[ys[ip], xs[ip]]),
        ))
    return componentes


# ==============================================================================
# Etapa 4 - Clasificación por forma
# ==============================================================================

def clasificar(componentes: list[Componente], cfg: Config) -> None:
    for c in componentes:
        max_elong = cfg.max_elongacion_pequena if c.area <= cfg.area_pequena else cfg.max_elongacion_grande
        if (c.area <= cfg.max_area_compacto and c.elongacion <= max_elong
                and max(c.ancho, c.alto) <= cfg.max_lado_compacto):
            c.clase = "compacto"
        else:
            c.clase = "extendido"


def detectar_haz(img: np.ndarray, cfg: Config) -> bool:
    """¿Hay una estructura grande y alargada? Se mira a media resolución (bloques 2x2)."""
    h, w = img.shape[0] // 2 * 2, img.shape[1] // 2 * 2
    media = img[:h, :w].reshape(h // 2, 2, w // 2, 2).mean(axis=(1, 3))
    for c in detectar(media, _config_haz(cfg)):
        # Medidas en píxeles de media resolución: área x4 y longitudes x2.
        if (c.area * 4 >= cfg.min_area_haz and max(c.ancho, c.alto) * 2 >= cfg.min_largo_haz
                and c.elongacion >= cfg.min_elongacion_haz):
            return True
    return False


def _config_haz(cfg: Config) -> Config:
    return replace(cfg, tam_celda=cfg.tam_celda_haz, min_area=cfg.min_area_haz // 4)


# ==============================================================================
# Etapa 5 - Selección del objetivo
# ==============================================================================

def seleccionar(componentes: list[Componente], previa: tuple[float, float] | None, cfg: Config,
                punta: tuple[float, float] | None = None) -> Componente | None:
    """Con objetivo previo: el compacto más cercano dentro de la puerta.
    Sin él: el compacto que esté en la punta del haz, si la hay (el ROA pone ahí el objeto) y,
    si no, el más cercano al centro de búsqueda."""
    compactos = [c for c in componentes if c.clase == "compacto"]
    if previa is not None:
        cerca = [c for c in compactos if math.dist((c.x, c.y), previa) <= cfg.puerta_px]
        return min(cerca, key=lambda c: math.dist((c.x, c.y), previa), default=None)
    cerca = [c for c in compactos if math.dist((c.x, c.y), cfg.centro_busqueda) <= cfg.radio_busqueda]
    if punta is not None:
        en_punta = [c for c in cerca if math.dist((c.x, c.y), punta) <= cfg.puerta_punta_px]
        if en_punta:
            return min(en_punta, key=lambda c: math.dist((c.x, c.y), punta))
    return min(cerca, key=lambda c: math.dist((c.x, c.y), cfg.centro_busqueda), default=None)


# ==============================================================================
# Etapa 6 - Centroide subpíxel, saturación y desvío
# ==============================================================================

def centroide_cog(img: np.ndarray, x: float, y: float, radio: int = 5) -> tuple[float, float]:
    """Centro de gravedad en un disco; img ya tiene el fondo restado."""
    for _ in range(3):
        ix, iy = int(round(x)), int(round(y))
        xa, ya = max(0, ix - radio), max(0, iy - radio)
        parche = np.clip(img[ya:iy + radio + 1, xa:ix + radio + 1], 0, None)
        yy, xx = np.mgrid[ya:ya + parche.shape[0], xa:xa + parche.shape[1]]
        w = np.where((xx - x) ** 2 + (yy - y) ** 2 <= radio * radio, parche, 0.0)
        s = w.sum()
        if s <= 0:
            break
        x, y = float((w * xx).sum() / s), float((w * yy).sum() / s)
    return x, y


def centroide_ventana(img: np.ndarray, x: float, y: float, sigma: float = 1.0) -> tuple[float, float]:
    """Centroide iterativo con ventana gaussiana (XWIN, como measureSpot de dpot)."""
    x_ini, y_ini = x, y
    radio = max(3, int(math.ceil(4 * sigma)))
    for _ in range(20):
        ix, iy = int(round(x)), int(round(y))
        xa, ya = max(0, ix - radio), max(0, iy - radio)
        parche = np.clip(img[ya:iy + radio + 1, xa:ix + radio + 1], 0, None)
        yy, xx = np.mgrid[ya:ya + parche.shape[0], xa:xa + parche.shape[1]]
        w = parche * np.exp(-((xx - x) ** 2 + (yy - y) ** 2) / (2 * sigma * sigma))
        s = w.sum()
        if s <= 0:
            break
        dx, dy = 2 * (w * (xx - x)).sum() / s, 2 * (w * (yy - y)).sum() / s
        x, y = x + float(dx), y + float(dy)
        if math.hypot(x - x_ini, y - y_ini) > 3:
            return x_ini, y_ini  # se ha escapado hacia un vecino
        if math.hypot(dx, dy) < 1e-3:
            break
    return x, y


def centroide_gauss(img: np.ndarray, x: float, y: float, radio: int = 4) -> tuple[float, float]:
    """Ajuste por mínimos cuadrados de una gaussiana circular + constante."""
    ix, iy = int(round(x)), int(round(y))
    xa, ya = max(0, ix - radio), max(0, iy - radio)
    parche = img[ya:iy + radio + 1, xa:ix + radio + 1].astype(np.float64)
    if min(parche.shape) < 3:
        return x, y
    yy, xx = np.mgrid[ya:ya + parche.shape[0], xa:xa + parche.shape[1]]

    def residuo(p):
        base, amp, cx, cy, s = p
        return (base + amp * np.exp(-((xx - cx) ** 2 + (yy - cy) ** 2) / (2 * s * s)) - parche).ravel()

    inferior = [-np.inf, 0, x - 2, y - 2, 0.4]
    superior = [np.inf, np.inf, x + 2, y + 2, float(max(5, radio))]
    p0 = [0.0, max(float(parche.max()), 1.0), x, y, 1.0]
    sol = least_squares(residuo, p0, bounds=(inferior, superior), max_nfev=50)
    return (float(sol.x[2]), float(sol.x[3])) if sol.success else (x, y)


def umbral_saturacion(img: np.ndarray, configurado: float | None = None) -> float:
    """RAW8 (y lo que da leer_imagen, en escala 0-255): 255. 16 bits sin escalar: 65280 (255 x 256)."""
    if configurado is not None:
        return configurado
    return 65280 if img.dtype == np.uint16 else 255


def esta_saturado(rois: list[np.ndarray], x: float, y: float, x0: int, y0: int, umbral: float = 255) -> bool:
    """Se mira en los fotogramas EN BRUTO, antes de mediana, corrección o filtro."""
    ix, iy = int(round(x)) - x0, int(round(y)) - y0
    return any(bool((r[max(0, iy - 2):iy + 3, max(0, ix - 2):ix + 3] >= umbral).any()) for r in rois)


def desvio_mount(x: float, y: float, ancho: int, alto: int, cfg) -> tuple[float, float]:
    """(dAz*cos El, dEl) en arcsec del objeto respecto al centro del sensor.

    No forma parte del detector (en C++ es calibration::bind); sirve para cualquier cámara: cfg
    solo necesita escala_arcsec_px, giro_deg y espejo (Config o Config585).
    """
    u = (x - (ancho - 1) / 2) * (-1 if cfg.espejo else 1)
    v = (alto - 1) / 2 - y  # hacia arriba = +El
    r = math.radians(cfg.giro_deg)
    d_az = (u * math.cos(r) + v * math.sin(r)) * cfg.escala_arcsec_px
    d_el = (-u * math.sin(r) + v * math.cos(r)) * cfg.escala_arcsec_px
    return d_az, d_el


# ==============================================================================
# Etapa 7 - Movimiento del campo estelar
# ==============================================================================

def posiciones_brillantes(img: np.ndarray, cfg: Config, maximo: int = 120) -> np.ndarray:
    """Posiciones (x, y) de las manchas grandes de UN fotograma completo, fuera del centro.

    Se usa 1 de cada 2 píxeles (rápido). Se excluyen la zona central y la columna que
    hay debajo: ahí están el objetivo y el haz láser (entra por abajo), que no se
    mueven y falsearían la votación.
    """
    sub = img[::2, ::2]
    muestra = sub[::4, ::4].astype(np.float32)
    fondo = float(np.median(muestra))
    sigma = max(1.4826 * float(np.median(np.abs(muestra - fondo))), 1.0)
    mascara = sub > fondo + 5 * sigma
    cx, cy, r = cfg.centro_busqueda[0] / 2, cfg.centro_busqueda[1] / 2, cfg.semilado_roi / 2
    mascara[max(0, int(cy - r)):, max(0, int(cx - r)):int(cx + r)] = False
    etiquetas, n = ndimage.label(mascara, structure=np.ones((3, 3)))
    if n == 0:
        return np.empty((0, 2))
    areas = np.bincount(etiquetas.ravel())[1:]
    cortes = ndimage.find_objects(etiquetas)
    orden = [i for i in np.argsort(areas)[::-1][:maximo] if areas[i] >= 3]
    return np.array([(cortes[i][1].start + cortes[i][1].stop - 1, cortes[i][0].start + cortes[i][0].stop - 1)
                     for i in orden], dtype=np.float64).reshape(-1, 2)  # (ini+fin-1)/2 * 2


def desplazamiento_campo(a: np.ndarray, b: np.ndarray, maximo: float = 400.0) -> tuple[float, float] | None:
    """Cada pareja (estrella en a, estrella en b) vota un desplazamiento; gana el más repetido."""
    if len(a) < 3 or len(b) < 3:
        return None
    d = (b[None, :, :] - a[:, None, :]).reshape(-1, 2)
    d = d[np.hypot(d[:, 0], d[:, 1]) <= maximo]
    if len(d) == 0:
        return None
    votos = (np.hypot(*(d[:, None, :] - d[None, :, :]).transpose(2, 0, 1)) < 4).sum(axis=1)
    i = int(np.argmax(votos))
    if votos[i] < 3:
        return None
    m = d[np.hypot(*(d - d[i]).T) < 4].mean(axis=0)
    return float(m[0]), float(m[1])


# ==============================================================================
# Orquestación fotograma a fotograma
# ==============================================================================

class DetectorSatelite:
    """Procesa los fotogramas en orden. Causal: solo usa el actual y los anteriores.

    Las variantes del método se pasan como funciones: detectar_manchas (firma de detectar) para
    las manchas de la imagen quieta y buscar_estrellas (firma de posiciones_brillantes).
    """

    def __init__(self, cfg: Config | None = None, calientes: list[tuple[int, int]] | None = None,
                 detectar_manchas=None, buscar_estrellas=None, limpiar=None,
                 localizar_punta=None):
        self.cfg = cfg or Config()
        self.detectar_manchas = detectar_manchas or detectar
        self.buscar_estrellas = buscar_estrellas or posiciones_brillantes
        self.limpiar = limpiar or (lambda img: img)  # supresión del haz en un solo fotograma
        self.localizar_punta = localizar_punta or (lambda img: None)  # (x, y) en la ROI
        self.calientes = calientes or []
        self.rois: deque = deque(maxlen=self.cfg.n_mediana)
        self.brillantes_previas: np.ndarray | None = None
        self.campos: deque = deque(maxlen=5)  # últimos desplazamientos del campo
        self.posicion: tuple[float, float] | None = None
        self.aciertos = 0
        self.fallos = 0
        self.confirmado = False
        self.n = 0
        self.umbral_saturado = 255.0
        self.publicada: tuple[float, float] | None = None
        self.ultima_imagen: tuple[np.ndarray, int, int, list[Componente]] | None = None

    def procesar(self, img: np.ndarray, archivo: str = "") -> Resultado:
        cfg = self.cfg
        t = [time.perf_counter()]

        def marca(nombre: str) -> None:
            t.append(time.perf_counter())
            res.tiempos_ms[nombre] = (t[-1] - t[-2]) * 1000

        res = Resultado(fotograma=self.n, archivo=archivo, estado="buscando")
        self.n += 1
        self.umbral_saturado = umbral_saturacion(img, cfg.saturacion)

        roi_bruta, x0, y0 = recortar_roi(img, cfg)
        roi = corregir_calientes(roi_bruta, x0, y0, self.calientes)
        self.rois.append((roi, roi_bruta.copy()))
        marca("recorte_y_calientes")

        brillantes = self.buscar_estrellas(img, cfg)
        if self.brillantes_previas is not None:
            res.desplazamiento_campo = desplazamiento_campo(self.brillantes_previas, brillantes)
        self.brillantes_previas = brillantes
        if res.desplazamiento_campo is None:
            res.avisos.append("campo_sin_medir")
        elif math.hypot(*res.desplazamiento_campo) < cfg.min_desplazamiento_campo:
            res.avisos.append("campo_quieto: la mediana no borra estrellas, el candidato puede ser una estrella")
        marca("movimiento_campo")

        if self._es_maniobra(res.desplazamiento_campo):
            res.estado = "inestable"
            res.avisos.append("maniobra: salto brusco del movimiento del campo")
            # No se mide: se vacía la ventana y se conserva el último valor confirmado.
            self.rois.clear()
            self.ultima_imagen = None
            if self.confirmado:
                res.x, res.y = self.publicada or self.posicion
            else:
                self.posicion, self.aciertos = None, 0
            return res

        if len(self.rois) < cfg.min_fotogramas:
            # Rellenando la ventana tras una maniobra: se sigue publicando el último valor.
            if self.confirmado:
                res.estado = "inestable"
                res.x, res.y = self.publicada or self.posicion
            return res

        quieta = mediana_temporal([r for r, _ in self.rois])
        marca("mediana")

        fondo, _ = fondo_y_ruido(quieta, cfg.tam_celda)
        componentes = self.detectar_manchas(quieta, cfg, x0, y0, fondo)
        clasificar(componentes, cfg)
        res.haz_visto = detectar_haz(quieta, cfg)
        self.ultima_imagen = (quieta, x0, y0, componentes)
        marca("deteccion")

        punta = None
        if self.posicion is None or self.fallos >= cfg.n_perdida:
            p = self.localizar_punta(quieta)
            punta = None if p is None else (p[0] + x0, p[1] + y0)
        elegido = seleccionar(componentes, self.posicion, cfg, punta)

        # Perdido y aparece otro compacto lejos: se empieza de cero con él.
        if elegido is None and self.confirmado and self.fallos >= cfg.n_perdida:
            elegido = seleccionar(componentes, None, cfg, punta)
            if elegido is not None:
                self.aciertos, self.confirmado, self.publicada = 0, False, None

        if elegido is None:
            if self.posicion is not None:
                self.fallos += 1
                if not self.confirmado:
                    self.posicion, self.aciertos, self.fallos, self.publicada = None, 0, 0, None
                else:
                    res.estado = "perdido" if self.fallos >= cfg.n_perdida else "siguiendo"
                    # Último valor congelado (docs/diseno/estados.md); medida_nueva = False.
                    res.x, res.y = self.publicada or self.posicion
            marca("centroide")
            return res

        resta, ruido_actual = self._resta_para_centroide(quieta, fondo)
        px, py = elegido.x_pico - x0, elegido.y_pico - y0
        # El radio de medida crece con el tamaño de la mancha (objetivos saturados).
        radio = max(5, int(math.ceil(0.6 * max(elegido.ancho, elegido.alto))))
        if elegido.area > cfg.area_pequena:
            px, py = int(round(elegido.x)) - x0, int(round(elegido.y)) - y0
        cog = centroide_cog(resta, px, py, radio)
        win = centroide_ventana(resta, *cog, sigma=max(1.0, radio / 4))
        gau = centroide_gauss(resta, *cog, radio=max(4, radio))
        res.centroides = {k: (v[0] + x0, v[1] + y0) for k, v in (("cog", cog), ("ventana", win), ("gauss", gau))}
        # Se publica "ventana", saturado o no: "cog" es la técnica con más error en las
        # pruebas (registro E7 y E9).
        res.saturado = esta_saturado([b for _, b in self.rois], *res.centroides["ventana"], x0, y0,
                                     self.umbral_saturado)
        final = res.centroides["ventana"]
        dudoso = ruido_actual is not None and self._dudoso(resta, ruido_actual, (final[0] - x0, final[1] - y0),
                                                           (elegido.x - x0, elegido.y - y0), radio)
        marca("centroide")

        self.posicion = (elegido.x, elegido.y)
        self.aciertos += 1
        self.fallos = 0
        self.confirmado = self.confirmado or self.aciertos >= cfg.m_confirmar
        res.estado = "siguiendo" if self.confirmado else "confirmando"
        res.snr = elegido.snr
        if dudoso:
            res.avisos.append("centroide_dudoso: sin señal en el fotograma actual o lejos de la detección")
            if self.publicada is not None:
                res.x, res.y = self.publicada
        else:
            res.medida_nueva = True
            res.x, res.y = self.publicada = final
        return res

    def _resta_para_centroide(self, quieta: np.ndarray, fondo: np.ndarray) -> tuple[np.ndarray, float | None]:
        """Imagen sin fondo donde medir y su ruido (None si es la mediana)."""
        if self.cfg.centroide == "mediana":
            return quieta - fondo, None
        actual = self._limpio = self.limpiar(self.rois[-1][0].astype(np.float32))
        if self.cfg.centroide == "resta":
            resta = actual - mediana_temporal([self.limpiar(r.astype(np.float32)) for r, _ in list(self.rois)[:-1]])
        else:
            resta = actual - fondo_y_ruido(actual, self.cfg.tam_celda)[0]
        muestra = resta[::4, ::4]
        ruido = 1.4826 * float(np.median(np.abs(muestra - np.median(muestra))))
        return resta, max(ruido, 0.5)

    def _dudoso(self, resta: np.ndarray, ruido: float, medido, detectado, radio: int) -> bool:
        x, y = (int(round(v)) for v in medido)
        # El objeto está en el haz si limpiar() ha cambiado los píxeles de alrededor.
        zona = (slice(max(0, y - 2), y + 3), slice(max(0, x - 2), x + 3))
        bruto = self.rois[-1][0][zona].astype(np.float32)
        en_haz = not np.array_equal(self._limpio[zona], bruto)
        salto = self.cfg.max_salto_en_haz_px if en_haz else self.cfg.max_salto_actual_px
        if math.dist(medido, detectado) > max(salto, 0.5 * radio):
            return True
        cima = resta[max(0, y - 2):y + 3, max(0, x - 2):x + 3]
        return cima.size == 0 or float(cima.max()) < self.cfg.min_snr_actual * ruido

    def _es_maniobra(self, campo: tuple[float, float] | None) -> bool:
        if campo is None:
            return False
        habitual = np.median(np.array(self.campos), axis=0) if len(self.campos) >= 3 else None
        self.campos.append(campo)
        if habitual is None:
            return False
        limite = max(self.cfg.salto_campo_px, self.cfg.salto_campo_rel * float(np.hypot(*habitual)))
        return math.dist(campo, habitual) > limite


# ==============================================================================
# Recortes para revisión visual
# ==============================================================================

def guardar_recorte(det: DetectorSatelite, res: Resultado, destino: Path, semilado: int = 64, zoom: int = 6) -> None:
    """Recorte ampliado de la imagen mediana: verde = elegido, amarillo = otros compactos."""
    if det.ultima_imagen is None:
        return
    quieta, x0, y0, componentes = det.ultima_imagen
    cx, cy = (res.x, res.y) if res.x is not None else det.cfg.centro_busqueda
    xa, ya = int(round(cx)) - semilado, int(round(cy)) - semilado
    parche = quieta[max(0, ya - y0):ya - y0 + 2 * semilado, max(0, xa - x0):xa - x0 + 2 * semilado]
    lo, hi = np.percentile(parche, (1, 99.7))
    gris = np.clip((parche - lo) / max(hi - lo, 1) * 255, 0, 255).astype(np.uint8)
    im = Image.fromarray(gris).resize((gris.shape[1] * zoom, gris.shape[0] * zoom), Image.NEAREST).convert("RGB")
    dibujo = ImageDraw.Draw(im)

    def circulo(x, y, color, r=8):
        u, v = (x - xa + 0.5) * zoom, (y - ya + 0.5) * zoom
        dibujo.ellipse([u - r * zoom, v - r * zoom, u + r * zoom, v + r * zoom], outline=color, width=2)

    for c in componentes:
        if c.clase == "compacto":
            circulo(c.x, c.y, (255, 220, 0))
    if res.x is not None:
        circulo(res.x, res.y, (0, 255, 0), 10)
    im.save(destino)


# ==============================================================================
# Línea de órdenes
# ==============================================================================

def main() -> None:
    ap = argparse.ArgumentParser(description="Detección de satélite (RASA) por objetivo quieto en el sensor.")
    sub = ap.add_subparsers(dest="orden", required=True)
    m = sub.add_parser("mapa", help="construir el mapa de píxeles calientes")
    m.add_argument("raiz", type=Path, help="carpeta CapObj de la cámara")
    m.add_argument("--salida", type=Path, required=True)
    d = sub.add_parser("detectar", help="procesar una serie (PNG, FIT o AVI)")
    d.add_argument("serie", type=Path)
    d.add_argument("--calientes", type=Path)
    d.add_argument("--centro", type=float, nargs=2, metavar=("X", "Y"), help="centro de búsqueda (px)")
    d.add_argument("--saturacion", type=float, help="valor de píxel saturado (por defecto, según formato)")
    d.add_argument("--json", type=Path, help="volcar los resultados a este fichero")
    d.add_argument("--recortes", type=Path, help="carpeta donde guardar un recorte por serie")
    args = ap.parse_args()
    cfg = Config()

    if args.orden == "mapa":
        mapa = construir_mapa_calientes(args.raiz, cfg)
        args.salida.parent.mkdir(parents=True, exist_ok=True)
        args.salida.write_text(json.dumps(mapa), encoding="utf-8")
        print(f"{len(mapa)} píxeles calientes -> {args.salida}")
        return

    if args.centro:
        cfg.centro_busqueda = tuple(args.centro)
    cfg.saturacion = args.saturacion
    calientes = []
    if args.calientes:
        calientes = [tuple(p) for p in json.loads(args.calientes.read_text(encoding="utf-8"))]
    det = DetectorSatelite(cfg, calientes)
    resultados = []
    for nombre_foto, img in leer_fotogramas(elegir_serie(args.serie)):
        r = det.procesar(img, nombre_foto)
        resultados.append(r)
        pos = "-"
        if r.x is not None:
            d_az, d_el = desvio_mount(r.x, r.y, img.shape[1], img.shape[0], cfg)
            pos = (f"({r.x:8.2f},{r.y:8.2f}) dAz={d_az:+7.1f}\" dEl={d_el:+7.1f}\" "
                   f"snr={r.snr or 0:5.1f} sat={r.saturado}")
        campo = "-" if r.desplazamiento_campo is None else "({:+.1f},{:+.1f})".format(*r.desplazamiento_campo)
        print(f"f{r.fotograma:03d} {r.estado:11s} {pos} haz={r.haz_visto} campo={campo} "
              f"t={sum(r.tiempos_ms.values()):.0f}ms")
    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps([asdict(r) for r in resultados], indent=1), encoding="utf-8")
    if args.recortes and resultados:
        args.recortes.mkdir(parents=True, exist_ok=True)
        nombre = f"{args.serie.parent.name}_{args.serie.name}.png"
        guardar_recorte(det, resultados[-1], args.recortes / nombre)


if __name__ == "__main__":
    main()
