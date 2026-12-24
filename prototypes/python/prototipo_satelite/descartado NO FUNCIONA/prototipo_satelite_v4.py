"""
PRUEBA — Prototipo de detección, centroide y clasificación del satélite (Issue #27 / Plan #14).

Este script NO forma parte del producto final (ver prototypes/python/README.md).
Sirve para comparar técnicas de fondo, detección, centroide subpíxel y clasificación
satélite vs. estrellas/láser sobre secuencias PNG sintéticas y reales del 28/10.

Registro de experimentos asociado: docs/experimentos/AAAA-MM-DD_deteccion_satelite.md
"""

from __future__ import annotations

import argparse
import json
import math
import time
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
from PIL import Image


#Que cojoncillos es esta clase:
#Representa una macha que todavia no sé que es hasta que rellene el atributo clase lase

@dataclass
class Candidato:
    id_local: int #id para el candidato de una misma captura, dos candidatos de distintas fotos pueden tener el mismo id
    bbox_proc: tuple[int, int, int, int] #Rectangulo dónde está la mancha
    x_pico: float #Coordenadas del píxel que más brilla
    y_pico: float
    area: int #area del rectángulo
    flujo: float #Luz total
    elongation: float #Para describir la forma de la mancha, cuanto más grande el numero más es un trazo, 1 si es un punto redondo
    angle_deg: float #Hacia dónnde va la raya inclinada en caso de elongation grande
    # Máscara o lista de píxeles del blob (opcional según método de detección)
    pixeles_yx: tuple[np.ndarray, np.ndarray] | None = None #Lista de coordenadas (ys, xs de los píxeles que forman la mancha)
    # Los 4 centroides a comparar, ya pasados a coordenadas crudas de la imagen original
    centroides_raw: dict[str, tuple[float, float]] = field(default_factory=dict) #diccionario para guardar 4 centros 
    fwhm_px: float = 0.0 #anchura de la mancha
    peak_adu_raw: float = 0.0 #Brillo máximo
    saturated: bool = False #Algún pixel llegó a 255 de luminosidad -- true
    es_laser: bool = False
    clase: str = "desconocido"  # "satelite" | "estrella" | "laser"


#Información sobre un fotograma ya procesado
@dataclass
class ResultadoFrame:
    indice: int #id fotograma
    archivo: str #archivo fuente
    saturados_global: int #Num pixeles con saturacion = 255
    candidatos: list[Candidato] # Lista de objetos Candidato en esa foto
    tiempos_ms: dict[str, float] #Diccionario de cúanto tardo cada etapa (necesito saberlo en c++ para ver si se puede llegar a 100ms/fotograma)


# ==============================================================================
# 0. Carga de datos
# ==============================================================================

#Carga el json ground_truth.json de las fotos en el directorio dir
def cargarSecuencia(dir: Path) -> tuple[list[Path], dict | None]:
    
    fotos = sorted(
        f for f in dir.iterdir()
        if f.is_file() and f.suffix.lower() == ".png"
    )
    if not fotos:
        fotos = sorted(
            f for f in dir.rglob("*")
            if f.is_file() and f.suffix.lower() == ".png"
        )

    rutaJson = dir / "ground_truth.json"
    gt = None
    if rutaJson.is_file():
        with rutaJson.open("r", encoding = "utf-8") as f:
            gt = json.load(f)

    return fotos, gt


def leerPngAPelo(ruta: Path) -> np.ndarray:
    with Image.open(ruta) as im:
        arr = np.array(im)

    if arr.ndim == 3:
        arr = arr[:, :, 0]

    return arr


# ==============================================================================
# Etapa 1 — Saturación EN BRUTO (antes de bayerSum, binning o cualquier filtro)
# ==============================================================================

def contar_saturados_global(img_cruda: np.ndarray, umbral: int = 255) -> int:
    return int(np.count_nonzero(img_cruda >= umbral))

def objeto_esta_saturado(
    img_cruda: np.ndarray,
    bbox_raw: tuple[int, int, int, int],
    umbral: int = 255,
) -> bool:
   
    h, w = img_cruda.shape[:2]  ##Me quedo con el alto y largo de la fto orig.
    x0, y0, x1, y1 = bbox_raw   ##Saco los limites de la submatriz a ver

    ##Me encargo de comprobar que los limites estan entre [0...w],[0...h]
    x0 = max(0, min(int(x0), w))
    x1 = max(0, min(int(x1), w))
    y0 = max(0, min(int(y0), h))
    y1 = max(0, min(int(y1), h))


    recorte = img_cruda[y0:y1, x0:x1] #Copia imagen
    if recorte.size == 0:  #No hay imagen
        return False

    return bool((recorte >= umbral).any())#Cuenta para toda la submatriz los pixeles que superen el umbral


# ==============================================================================
# Etapa 2 — Preprocesado por cámara
# ==============================================================================


#ESTA FUNCIÓN ES DE USO EXCLUSIVO PARA LA CAMARA ASI585MCPro + SFEL-RX600 PARA SEPARAR EL PATRÓN RGGB Y TENER UNA IMAGEN MONOCROMA
def bayer_sum_2x2(img_cruda: np.ndarray) -> np.ndarray:
    h, w = img_cruda.shape[:2]
    h2, w2 = h // 2, w // 2 #div entera por si llega con dimensiones impares para no dejar una columna/fila con quien agrupar

    img = img_cruda[:h2 * 2, :w2 * 2].astype(np.float32) #de 0 a 2*h2 y de 0 a 2*w2

    return (img[0::2, 0::2] + img[0::2, 1::2]+ img[1::2, 0::2]+ img[1::2, 1::2])
#img tras recortarla a numeros pares
#           col 0   col 1   col 2   col 3
#   fila 0 [  A  ,   B  ,   C  ,   D  ]
#   fila 1 [  E  ,   F  ,   G  ,   H  ]
#   fila 2 [  I  ,   J  ,   K  ,   L  ]
#   fila 3 [  M  ,   N  ,   O  ,   P  ]

#Lo que devuelvo
#   [[ A+B+E+F ,  C+D+G+H ],
#   [ I+J+M+N ,  K+L+O+P ]]

#FUNCIÓN PARA OBTENER LAS COORDENADAS ORIGINALES DE LA IMAGEN RAW DESDE UNA IMAGEN REDUCIDA A GRIS CON LA FUNCIÓN bayer_sum_2x2
def gris_a_raw(x_grey: float, y_grey: float) -> tuple[float, float]:
    return 2.0 * x_grey + 0.5, 2.0 * y_grey + 0.5

#REDUCCIÓN DE DIMENSIONES PARA IMÁGENES MONOCROMAS
def binning_nxn(img: np.ndarray, factor: int) -> np.ndarray:
    if factor <= 1: #nada que reducir
        return img.astype(np.float32, copy=False)
    
    h, w = img.shape[:2]#Cojo las primeras dimensiones hxw
    h_out, w_out = h // factor, w // factor #Calculo como quedaría la nueva dimensión reducida según el factor que me han dado
    if h_out == 0 or w_out == 0:
        raise ValueError(f"El factor {factor} es mayor que la imagen ({h}x{w})")
    
    recorte = img[: h_out * factor, : w_out * factor].astype(np.float32, copy=False)
    return recorte.reshape(h_out, factor, w_out, factor).sum(axis=(1, 3)) #devuelvo una matriz reducida 


def _box_mean(img: np.ndarray, radio: int) -> np.ndarray:
    """Media en caja (2*radio+1)x(2*radio+1) mediante imagen integral (estilo dpot::detection::boxMean)."""
    h, w = img.shape[:2]
    if radio <= 0:
        return img.astype(np.float32, copy=False)

    s = np.zeros((h + 1, w + 1), dtype=np.float64)
    s[1:, 1:] = np.cumsum(np.cumsum(img.astype(np.float64), axis=0), axis=1)

    ys = np.arange(h)
    xs = np.arange(w)
    y0 = np.maximum(0, ys - radio)
    y1 = np.minimum(h, ys + radio + 1)
    x0 = np.maximum(0, xs - radio)
    x1 = np.minimum(w, xs + radio + 1)

    suma = (
        s[y1[:, None], x1[None, :]]
        - s[y0[:, None], x1[None, :]]
        - s[y1[:, None], x0[None, :]]
        + s[y0[:, None], x0[None, :]]
    )
    area = (y1 - y0)[:, None] * (x1 - x0)[None, :]
    return (suma / area).astype(np.float32)

#|valores - mediana|
def _mad_sigma(valores: np.ndarray, mediana: float, suelo: float = 1.0) -> float:
    if valores.size == 0:
        return suelo
    mad = float(np.median(np.abs(valores - mediana)))
    return max(1.4826 * mad, suelo)

#Crea un mapa de qué pixeles son cielo útil y cuales son la tapa pocha de la camara 585 así el algoritmo que calcula el brillo del fondo del cielo y más tiene menos pixeles que tocar
def calcular_mascara_diafragma(img_proc: np.ndarray) -> np.ndarray:
    h, w = img_proc.shape[:2]
    min_dim = min(h, w)
    #Para que no explote si le paso una matriz chica
    if min_dim < 16:
        return np.ones((h, w), dtype=bool)

    tam_esq = max(4, min(40, min_dim // 12))
    radio_centro = max(8, min(100, min_dim // 6))

    esquinas = np.concatenate([ #array con las 4 esquinas de la foto
        img_proc[:tam_esq, :tam_esq].ravel(),
        img_proc[:tam_esq, w - tam_esq :].ravel(),
        img_proc[h - tam_esq :, :tam_esq].ravel(),
        img_proc[h - tam_esq :, w - tam_esq :].ravel(),
    ])
    cy, cx = h // 2, w // 2 #coordenadas centro por defecto
    #      col: 0  1  2  3  4  5  6  7
    #fila 0     .  .  .  .  .  .  .  .
    #fila 1     .  .  .  .  .  .  .  .
    #fila 2     .  . [a  b  c  d] .  .
    #fila 3     .  . [e  f  g  h] .  .
    #fila 4     .  . [i  j  k  l] .  .    ← cy = 4
    #fila 5     .  . [m  n  o  p] .  .
    #fila 6     .  .  .  .  .  .  .  .
    #fila 7     .  .  .  .  .  .  .  .
    #                       ↑
    #                     cx = 4

    # centro = [a b c d e f g h i j k l m n o p]
    centro = img_proc[
        max(0, cy - radio_centro) : min(h, cy + radio_centro),
        max(0, cx - radio_centro) : min(w, cx + radio_centro),
    ].ravel()

    #Saco las medianas para ver si está la máscara del telescopio rara en el siguiente if
    med_esq = float(np.median(esquinas))
    med_cen = float(np.median(centro))
    sigma_cen = _mad_sigma(centro, med_cen)#Nivel de ruido del fondo del cielo

    #Hay mirilla o todo es el cielo?
    if med_cen - med_esq < max(5.0, 0.25 * med_cen, 3.0 * sigma_cen):
        return np.ones((h, w), dtype=bool)

    umbral = 0.5 * (med_esq + med_cen) #variable para decidir si un pixel es la mirilla o cielo
    campo = img_proc > umbral

    # Erosión hacia dentro como boxMean(..., 45) > 0.999 en dpot, escalada al tamaño de imagen.
    radio_erosion = max(2, min(45, int(round(min_dim * 0.04)))) #cuanto miro a los lados del pixel p
    cerca = _box_mean(campo.astype(np.float32), radio_erosion) #hago una matriz con valores [0.0, 1.0] con la proporcion de cuantos vecinos son cielo
    interior = cerca > 0.999 #Elimino en esta matriz los pixeles que eran ruido cerca del borde del telescopio

    if np.count_nonzero(interior) < max(16, int(0.01 * h * w)):
        return campo if np.count_nonzero(campo) > 0 else np.ones((h, w), dtype=bool)
    return interior


# ==============================================================================
# Etapa 3 — Estimación de fondo y ruido (comparar 2-3 técnicas)
# ==============================================================================

#Cojo la foto y le saco la mediana de brillo y la desviacion de brillo y devuelvo 2 matrices de tam h,2 con la mediana de brillo y la desciacion de brillo
def fondo_global_robusto(img: np.ndarray, mascara: np.ndarray | None = None, ) -> tuple[np.ndarray, np.ndarray]:
    h, w = img.shape[:2]
    pix = img[mascara] if mascara is not None else img.ravel()#obtener vector de pixeles buenos
    if pix.size == 0:
        pix = img.ravel()

    bg = float(np.median(pix))#Mediana de los pixeles validos
    sigma = _mad_sigma(pix, bg, suelo=1.0)#Calculo ruido

    mapa_bg = np.full((h, w), bg, dtype=np.float32)#Matriz de la mediana ~ brillo similar al fondo
    mapa_sigma = np.full((h, w), sigma, dtype=np.float32)#Matriz de sigma, cuanto es la desviacion del ruido en el fondo, si se acerca a 1 hay muy poco ruido, con valores altos de sigma pues hay mas ruido en el fondo
    return mapa_bg, mapa_sigma

#Este algoritmo hace lo mismo que el de arriba pero en submatrices de tam_celdaXtam_celda, entonces hay una bg_local y sigma_local para cada submatriz
def fondo_rejilla_celdas(img: np.ndarray,tam_celda: int = 128,mascara: np.ndarray | None = None,) -> tuple[np.ndarray, np.ndarray]:
    h, w = img.shape[:2]
    pix_global = img[mascara] if mascara is not None else img.ravel()
    if pix_global.size == 0:
        pix_global = img.ravel()
    bg_global = float(np.median(pix_global))
    sigma_global = _mad_sigma(pix_global, bg_global, suelo=1.0)

    mapa_bg = np.full((h, w), bg_global, dtype=np.float32)
    mapa_sigma = np.full((h, w), sigma_global, dtype=np.float32)

    celda = max(16, int(tam_celda))
    stride = 2 if celda >= 128 else 1

    for y0 in range(0, h, celda):
        y1 = min(h, y0 + celda)
        for x0 in range(0, w, celda):
            x1 = min(w, x0 + celda)
            bloque = img[y0:y1:stride, x0:x1:stride]
            if mascara is not None:
                m_bloque = mascara[y0:y1:stride, x0:x1:stride]
                vals = bloque[m_bloque]
            else:
                vals = bloque.ravel()

            if vals.size >= 16:
                bg_c = float(np.median(vals))
                sig_c = _mad_sigma(vals, bg_c, suelo=1.0)
            else:
                bg_c = bg_global
                sig_c = sigma_global

            mapa_bg[y0:y1, x0:x1] = bg_c
            mapa_sigma[y0:y1, x0:x1] = sig_c

    return mapa_bg, mapa_sigma


#algoritmo de los donuts: sabiendo las coordenadas cx, cy de un objeto en la imagen img mide el cielo en forma de donut alrededor de este objeto (sin incluirlo para que su luz no altere bg ni sigma)
def fondo_local_anillo(img: np.ndarray,cx: float,cy: float,r_int: float,r_ext: float,mascara: np.ndarray | None = None,) -> tuple[float, float]:
    h, w = img.shape[:2]
    x0 = max(0, int(math.floor(cx - r_ext)))
    x1 = min(w, int(math.ceil(cx + r_ext)) + 1)
    y0 = max(0, int(math.floor(cy - r_ext)))
    y1 = min(h, int(math.ceil(cy + r_ext)) + 1)

    if x0 >= x1 or y0 >= y1: #Por si alguien se sale de los limites de la foto (no creo que pase verdad?)
        pix = img[mascara] if mascara is not None else img.ravel()
        bg = float(np.median(pix)) if pix.size else 0.0
        return bg, _mad_sigma(pix, bg, suelo=0.5)

    yy, xx = np.ogrid[y0:y1, x0:x1]#vector fila y columna
    r2 = (xx - cx) ** 2 + (yy - cy) ** 2 #matriz de distancias euclideas con el centro del rectangulo formado por x0, x1, y0, y1
    sel = (r2 >= r_int * r_int) & (r2 <= r_ext * r_ext)#Descarto las que esten fuera del anillo
    if mascara is not None:
        sel &= mascara[y0:y1, x0:x1]

    vals = img[y0:y1, x0:x1][sel]
    if vals.size < 8:#anillo me deja con muy pocos valores asi que lo hago sobre la imagen con la mascara de entrada
        pix = img[mascara] if mascara is not None else img.ravel()
        if pix.size == 0:
            return 0.0, 0.5
        bg = float(np.median(pix))
        return bg, _mad_sigma(pix, bg, suelo=0.5)

    bg_local = float(np.median(vals))
    sigma_local = _mad_sigma(vals, bg_local, suelo=0.5)
    return bg_local, sigma_local


# ==============================================================================
# Etapa 4 — Detección de candidatos (umbral k*sigma)
# ==============================================================================

#Mejorar la detección de satelites tenues reduciendo el ruido
def suavizar_gaussiano(img: np.ndarray, sigma_gauss: float) -> np.ndarray:
    img_f = img.astype(np.float32, copy=False)
    if sigma_gauss <= 0.0:
        return img_f

    radio = max(1, int(math.ceil(3.0 * sigma_gauss))) #el radio del kernel de una dim
    offs = np.arange(-radio, radio + 1, dtype=np.float32) #Array con la distancia de los vecinos al pixel central [-3, -2, -1, 0, 1, 2, 3] con radio = 3 por ejemplo
    kernel = np.exp(-0.5 * (offs / float(sigma_gauss)) ** 2) #Distribucion normal para el vector e^(-(offs^2) / (2 * sigma^2))
    kernel /= kernel.sum()#Normalizo los elementos dividiendolos por su total

    pad_x = np.pad(img_f, ((0, 0), (radio, radio)), mode="edge")#Relleno nada arriba y abajo, radio veces a la izq derecha con el valor del borde
    temp = np.zeros_like(img_f, dtype=np.float32)#array de 0s como img_f (array bidimensional) de floats
    w = img_f.shape[1]
    for i, kv in enumerate(kernel):
        temp += kv * pad_x[:, i : i + w]

    #Vuelvo a aplicar el kernel ahora iterando por filas para simular una convolucion 2D que no repite tantas operaciones
    pad_y = np.pad(temp, ((radio, radio), (0, 0)), mode="edge")#Relleno radio veces arriba y abajo con el valor del borde, nada izq y der.
    out = np.zeros_like(img_f, dtype=np.float32)
    h = img_f.shape[0]
    for i, kv in enumerate(kernel):
        out += kv * pad_y[i : i + h, :]
    return out


def _momentos_elongacion(xs: np.ndarray, ys: np.ndarray, pesos: np.ndarray) -> tuple[float, float, float, float]:
    """Devuelve (x_cent, y_cent, elongation, angle_deg) ponderados por `pesos` >= 0."""
    w = np.maximum(pesos.astype(np.float64), 0.0)
    s = float(w.sum())
    if s <= 0.0:
        xm = float(xs.mean()) if xs.size else 0.0
        ym = float(ys.mean()) if ys.size else 0.0
        return xm, ym, 1.0, 0.0

    xf = xs.astype(np.float64)
    yf = ys.astype(np.float64)
    cx = float((w * xf).sum() / s)
    cy = float((w * yf).sum() / s)
    dx = xf - cx
    dy = yf - cy

    a = float((w * dx * dx).sum() / s)
    c = float((w * dy * dy).sum() / s)
    cxy = float((w * dx * dy).sum() / s)

    tr = 0.5 * (a + c)
    disc = math.sqrt(max(0.0, tr * tr - (a * c - cxy * cxy)))
    l1 = tr + disc
    l2 = tr - disc
    elong = math.sqrt(l1 / l2) if l2 > 1e-12 else 1.0
    if l2 <= 1e-12 and l1 > 1e-6:
        elong = max(1.0, math.sqrt(l1 / 1e-3))
    angle_deg = 0.5 * math.degrees(math.atan2(2.0 * cxy, a - c))
    return cx, cy, elong, angle_deg


def detectar_picos_detect_stars(
    img: np.ndarray,
    mapa_bg: np.ndarray,
    mapa_sigma: np.ndarray,
    k: float,
    mascara: np.ndarray | None = None,
) -> list[Candidato]:
    h, w = img.shape[:2]
    if h < 7 or w < 7:
        return []

    centro = img[3 : h - 3, 3 : w - 3]
    bg = mapa_bg[3 : h - 3, 3 : w - 3]
    sd = mapa_sigma[3 : h - 3, 3 : w - 3]

    cond = centro >= bg + k * sd
    if mascara is not None:
        cond &= mascara[3 : h - 3, 3 : w - 3]

    # Máximo local 3x3 con el mismo desempate que dpot::detection::detectStars
    cond &= centro > img[3 : h - 3, 2 : w - 4]   # izq
    cond &= centro > img[2 : h - 4, 2 : w - 4]   # sup-izq
    cond &= centro > img[2 : h - 4, 3 : w - 3]   # sup
    cond &= centro > img[2 : h - 4, 4 : w - 2]   # sup-der
    cond &= centro >= img[3 : h - 3, 4 : w - 2]  # der
    cond &= centro >= img[4 : h - 2, 2 : w - 4]  # inf-izq
    cond &= centro >= img[4 : h - 2, 3 : w - 3]  # inf
    cond &= centro >= img[4 : h - 2, 4 : w - 2]  # inf-der

    lit = bg + 3.0 * sd
    vecinos_enc = (
        (img[3 : h - 3, 2 : w - 4] > lit).astype(np.uint8)
        + (img[3 : h - 3, 4 : w - 2] > lit).astype(np.uint8)
        + (img[2 : h - 4, 3 : w - 3] > lit).astype(np.uint8)
        + (img[4 : h - 2, 3 : w - 3] > lit).astype(np.uint8)
    )
    cond &= vecinos_enc >= 2

    ys_p, xs_p = np.nonzero(cond)
    ys_p += 3
    xs_p += 3

    candidatos_bruto: list[Candidato] = []
    for y, x in zip(ys_p.tolist(), xs_p.tolist()):
        x0, x1 = max(0, x - 2), min(w - 1, x + 2)
        y0, y1 = max(0, y - 2), min(h - 1, y + 2)
        parche = img[y0 : y1 + 1, x0 : x1 + 1]
        bg_c = float(mapa_bg[y, x])
        pesos = np.maximum(parche - bg_c, 0.0)
        flujo = float(pesos.sum())
        if flujo <= 0.0:
            continue

        yy, xx = np.mgrid[y0 : y1 + 1, x0 : x1 + 1]
        _, _, elong, angle_deg = _momentos_elongacion(xx.ravel(), yy.ravel(), pesos.ravel())
        area = int(np.count_nonzero(pesos > 0.0))

        candidatos_bruto.append(
            Candidato(
                id_local=0,
                bbox_proc=(x0, y0, x1, y1),
                x_pico=float(x),
                y_pico=float(y),
                area=area,
                flujo=flujo,
                elongation=elong,
                angle_deg=angle_deg,
                pixeles_yx=None,
            )
        )

    candidatos_bruto.sort(key=lambda c: c.flujo, reverse=True)
    # Supresión por separación mínima (estilo dpot DetectorOptions::minSeparation).
    min_sep2 = 6.0 * 6.0
    max_stars = 500
    kept: list[Candidato] = []
    for c in candidatos_bruto:
        if len(kept) >= max_stars:
            break
        if all((c.x_pico - k_c.x_pico) ** 2 + (c.y_pico - k_c.y_pico) ** 2 >= min_sep2 for k_c in kept):
            c.id_local = len(kept)
            kept.append(c)
    return kept


def detectar_blobs(
    img: np.ndarray,
    mapa_bg: np.ndarray,
    mapa_sigma: np.ndarray,
    k: float,
    min_pixels: int,
    conectividad: int = 8,
    mascara: np.ndarray | None = None,
) -> list[Candidato]:
    h, w = img.shape[:2]
    activa = img >= mapa_bg + k * mapa_sigma
    if mascara is not None:
        activa &= mascara

    indices_fg = np.flatnonzero(activa.ravel())
    if indices_fg.size == 0:
        return []

    # Borde False de 1 píxel para evitar comprobaciones de límites en el BFS/DFS.
    wp = w + 2
    hp = h + 2
    pad = bytearray(wp * hp)
    ys_fg = indices_fg // w
    xs_fg = indices_fg % w
    for yf, xf in zip(ys_fg.tolist(), xs_fg.tolist()):
        pad[(yf + 1) * wp + (xf + 1)] = 1

    if conectividad == 4:
        vecinos = (-1, 1, -wp, wp)
    else:
        vecinos = (-1, 1, -wp, wp, -wp - 1, -wp + 1, wp - 1, wp + 1)

    candidatos: list[Candidato] = []
    stack: list[int] = []
    semillas = ((ys_fg + 1) * wp + (xs_fg + 1)).tolist()

    for seed in semillas:
        if not pad[seed]:
            continue
        pad[seed] = 0
        stack.append(seed)
        comp_xs: list[int] = []
        comp_ys: list[int] = []

        while stack:
            cur = stack.pop()
            yp, xp = divmod(cur, wp)
            comp_ys.append(yp - 1)
            comp_xs.append(xp - 1)
            for off in vecinos:
                nb = cur + off
                if pad[nb]:
                    pad[nb] = 0
                    stack.append(nb)

        if len(comp_xs) < min_pixels:
            continue

        ys = np.asarray(comp_ys, dtype=np.int32)
        xs = np.asarray(comp_xs, dtype=np.int32)
        vals = img[ys, xs]
        bgs = mapa_bg[ys, xs]
        pesos = vals - bgs
        flujo = float(np.maximum(pesos, 0.0).sum())
        if flujo <= 0.0:
            continue

        idx_max = int(np.argmax(vals))
        x_pico = float(xs[idx_max])
        y_pico = float(ys[idx_max])
        x0, x1 = int(xs.min()), int(xs.max())
        y0, y1 = int(ys.min()), int(ys.max())
        _, _, elong, angle_deg = _momentos_elongacion(xs, ys, pesos)

        candidatos.append(
            Candidato(
                id_local=0,
                bbox_proc=(x0, y0, x1, y1),
                x_pico=x_pico,
                y_pico=y_pico,
                area=int(xs.size),
                flujo=flujo,
                elongation=elong,
                angle_deg=angle_deg,
                pixeles_yx=(ys, xs),
            )
        )

    candidatos.sort(key=lambda c: c.flujo, reverse=True)
    for i, c in enumerate(candidatos):
        c.id_local = i
    return candidatos


# ==============================================================================
# Etapa 5 — Las 4 técnicas de centroide subpíxel
# ==============================================================================

def centroide_umbral(
    img: np.ndarray,
    mapa_bg: np.ndarray,
    cand: Candidato,
) -> tuple[float, float]:
    h, w = img.shape[:2]
    if cand.pixeles_yx is not None:
        ys, xs = cand.pixeles_yx
        pesos = np.maximum(img[ys, xs] - mapa_bg[ys, xs], 0.0).astype(np.float64)
        xf = xs.astype(np.float64)
        yf = ys.astype(np.float64)
    else:
        ix = int(round(cand.x_pico))
        iy = int(round(cand.y_pico))
        x0, x1 = max(0, ix - 2), min(w, ix + 3)
        y0, y1 = max(0, iy - 2), min(h, iy + 3)
        if x0 >= x1 or y0 >= y1:
            return cand.x_pico, cand.y_pico
        parche = img[y0:y1, x0:x1] - mapa_bg[y0:y1, x0:x1]
        pesos = np.maximum(parche, 0.0).astype(np.float64)
        yy, xx = np.mgrid[y0:y1, x0:x1]
        xf = xx.astype(np.float64)
        yf = yy.astype(np.float64)

    sw = float(pesos.sum())
    if sw <= 0.0:
        return cand.x_pico, cand.y_pico
    return float((pesos * xf).sum() / sw), float((pesos * yf).sum() / sw)


def centroide_cog(
    img: np.ndarray,
    bg: float,
    sigma: float,
    x0: float,
    y0: float,
    rcog: float,
) -> tuple[float, float, float]:
    h, w = img.shape[:2]
    r_int = max(1, int(math.ceil(rcog)))
    r2_max = float(rcog) * float(rcog)

    cx, cy = float(x0), float(y0)
    sigma_cog = 1.0

    for _ in range(2):
        ix = int(round(cx))
        iy = int(round(cy))
        xa, xb = max(0, ix - r_int), min(w, ix + r_int + 1)
        ya, yb = max(0, iy - r_int), min(h, iy + r_int + 1)
        if xa >= xb or ya >= yb:
            return cx, cy, sigma_cog

        yy, xx = np.mgrid[ya:yb, xa:xb]
        dentro = (xx - ix) ** 2 + (yy - iy) ** 2 <= r2_max
        vals = img[ya:yb, xa:xb] - float(bg)

        sel = dentro & (vals >= 3.0 * float(sigma))
        if not np.any(sel):
            # Respaldo para fuentes muy tenues (SNR < 3) sin perder la medida.
            sel = dentro & (vals > 0.0)
        if not np.any(sel):
            return cx, cy, sigma_cog

        v = vals[sel].astype(np.float64)
        xf = xx[sel].astype(np.float64)
        yf = yy[sel].astype(np.float64)
        sw = float(v.sum())
        if sw <= 0.0:
            return cx, cy, sigma_cog

        cx = float((v * xf).sum() / sw)
        cy = float((v * yf).sum() / sw)
        mxx = float((v * (xf - cx) ** 2).sum() / sw)
        myy = float((v * (yf - cy) ** 2).sum() / sw)
        sigma_cog = math.sqrt(max(0.25, 0.5 * (mxx + myy)))

    return cx, cy, sigma_cog


def centroide_win(
    img: np.ndarray,
    bg: float,
    cx_cog: float,
    cy_cog: float,
    sigma_cog: float,
    max_iter: int = 20,
    tol: float = 1e-4,
) -> tuple[float, float]:
    h, w = img.shape[:2]
    sig = max(0.5, float(sigma_cog))
    inv_2sig2 = 1.0 / (2.0 * sig * sig)
    r = max(2, int(math.ceil(4.0 * sig)))
    max_drift = max(3.0, 2.0 * sig)

    ux, uy = float(cx_cog), float(cy_cog)
    for _ in range(max_iter):
        ix = int(round(ux))
        iy = int(round(uy))
        xa, xb = max(0, ix - r), min(w, ix + r + 1)
        ya, yb = max(0, iy - r), min(h, iy + r + 1)
        if xa >= xb or ya >= yb:
            return float(cx_cog), float(cy_cog)

        yy, xx = np.mgrid[ya:yb, xa:xb]
        dx = xx.astype(np.float64) - ux
        dy = yy.astype(np.float64) - uy
        r2 = dx * dx + dy * dy
        dentro = r2 <= float(r * r)

        flux = np.maximum(0.0, img[ya:yb, xa:xb].astype(np.float64) - float(bg))
        pesos = np.where(dentro, flux * np.exp(-r2 * inv_2sig2), 0.0)
        sw = float(pesos.sum())
        if sw <= 0.0:
            break

        step_x = 2.0 * float((pesos * dx).sum()) / sw
        step_y = 2.0 * float((pesos * dy).sum()) / sw
        ux += step_x
        uy += step_y

        if math.hypot(ux - cx_cog, uy - cy_cog) > max_drift or not (math.isfinite(ux) and math.isfinite(uy)):
            return float(cx_cog), float(cy_cog)
        if math.hypot(step_x, step_y) < tol:
            break

    return ux, uy


def _gauss_newton_isotropica(
    xx: np.ndarray, yy: np.ndarray, zz: np.ndarray, p0: np.ndarray, max_iter: int = 20
) -> np.ndarray:
    """Ajuste Gauss-Newton puro en numpy para una gaussiana 2D isotrópica (respaldo sin scipy)."""
    p = p0.astype(np.float64).copy()  # [bg, A, cx, cy, sigma]
    lam = 1e-2
    for _ in range(max_iter):
        bg, amp, cx, cy, sig = p
        sig = max(0.3, sig)
        dx = xx - cx
        dy = yy - cy
        r2 = dx * dx + dy * dy
        e = np.exp(-r2 / (2.0 * sig * sig))
        res = (bg + amp * e) - zz

        J = np.empty((zz.size, 5), dtype=np.float64)
        J[:, 0] = 1.0
        J[:, 1] = e
        J[:, 2] = amp * e * dx / (sig * sig)
        J[:, 3] = amp * e * dy / (sig * sig)
        J[:, 4] = amp * e * r2 / (sig * sig * sig)

        JTJ = J.T @ J + lam * np.eye(5)
        JTr = J.T @ res
        try:
            delta = np.linalg.solve(JTJ, -JTr)
        except np.linalg.LinAlgError:
            break
        p_new = p + delta
        p_new[4] = max(0.3, p_new[4])
        if np.linalg.norm(delta) < 1e-4:
            p = p_new
            break
        p = p_new
    return p


def centroide_gaussiano_2d(
    img: np.ndarray,
    bg: float,
    x0: float,
    y0: float,
    radio_parche: int,
) -> tuple[float, float]:
    h, w = img.shape[:2]
    r = max(2, int(radio_parche))
    ix = int(round(x0))
    iy = int(round(y0))
    xa, xb = max(0, ix - r), min(w, ix + r + 1)
    ya, yb = max(0, iy - r), min(h, iy + r + 1)
    if xb - xa < 3 or yb - ya < 3:
        return float(x0), float(y0)

    parche = img[ya:yb, xa:xb].astype(np.float64)
    yy, xx = np.mgrid[ya:yb, xa:xb]
    xf = xx.ravel().astype(np.float64)
    yf = yy.ravel().astype(np.float64)
    zf = parche.ravel()

    # Inicialización robusta a partir de momentos del parche sobre `bg`.
    pesos = np.maximum(zf - float(bg), 0.0)
    sw = float(pesos.sum())
    if sw <= 0.0:
        return float(x0), float(y0)

    amp0 = max(1.0, float(parche.max() - bg))
    cx_init = float((pesos * xf).sum() / sw)
    cy_init = float((pesos * yf).sum() / sw)
    mxx = float((pesos * (xf - cx_init) ** 2).sum() / sw)
    myy = float((pesos * (yf - cy_init) ** 2).sum() / sw)
    sig0 = max(0.5, math.sqrt(max(0.25, 0.5 * (mxx + myy))))

    p0 = np.array([bg, amp0, x0, y0, sig0], dtype=np.float64)
    pf = _gauss_newton_isotropica(xf, yf, zf, p0)
    cx_fit, cy_fit = float(pf[2]), float(pf[3])
    if math.isfinite(cx_fit) and math.isfinite(cy_fit) and xa <= cx_fit <= xb - 1 and ya <= cy_fit <= yb - 1:
        return cx_fit, cy_fit
    return float(x0), float(y0)


# ==============================================================================
# Etapa 6 — Clasificación: satélite vs. estrella vs. haz láser
# ==============================================================================

def _toca_borde(
    bbox: tuple[int, int, int, int],
    shape_img: tuple[int, int],
    mascara: np.ndarray | None = None,
    margen: int = 2,
) -> bool:
    h, w = shape_img[:2]
    x0, y0, x1, y1 = bbox
    if x0 <= margen or y0 <= margen or x1 >= w - 1 - margen or y1 >= h - 1 - margen:
        return True
    if mascara is not None:
        xa, xb = max(0, x0 - margen), min(w, x1 + margen + 1)
        ya, yb = max(0, y0 - margen), min(h, y1 + margen + 1)
        if not np.all(mascara[ya:yb, xa:xb]):
            return True
    return False


def filtrar_haz_laser(
    candidatos: list[Candidato],
    shape_img: tuple[int, int],
    mascara: np.ndarray | None = None,
    solo_lineas: bool = False,
) -> list[Candidato]:
    h, w = shape_img[:2]
    min_dim = min(h, w)
    long_min_linea = max(20.0, 0.08 * min_dim)
    area_min_haz = max(40, int(0.0004 * h * w))

    for cand in candidatos:
        x0, y0, x1, y1 = cand.bbox_proc
        diag = math.hypot(x1 - x0, y1 - y0)
        toca = _toca_borde(cand.bbox_proc, shape_img, mascara=mascara, margen=2)

        es_haz_largo = cand.elongation >= 4.5 and (diag >= long_min_linea or cand.area >= area_min_haz)
        es_cono_grande = cand.elongation >= 2.5 and cand.area >= max(150, int(0.0006 * h * w))
        es_haz_borde = toca and cand.elongation >= 3.0 and diag >= max(16.0, 0.06 * min_dim)
        es_cono_borde = toca and diag >= 0.25 * min_dim and cand.area >= max(120, int(0.002 * h * w))

        es_haz = es_haz_largo or es_cono_grande or es_haz_borde or es_cono_borde
        if solo_lineas:  # PSF ancha (585MC): estrellas solapadas parecen conos
            es_haz = cand.elongation >= 6.0
        if es_haz:
            cand.es_laser = True
            cand.clase = "laser"
    return candidatos


def _coord_asociacion(cand: Candidato) -> tuple[float, float]:
    for clave in ("win", "cog", "umbral"):
        if clave in cand.centroides_raw:
            return cand.centroides_raw[clave]
    return cand.x_pico, cand.y_pico


def asociar_entre_frames(
    cands_prev: list[Candidato],
    cands_curr: list[Candidato],
    radio_max: float,
) -> list[tuple[Candidato, Candidato, float, float]]:
    prev_val = [c for c in cands_prev if not c.es_laser and c.clase != "laser"]
    curr_val = [c for c in cands_curr if not c.es_laser and c.clase != "laser"]
    if not prev_val or not curr_val:
        return []

    pos_prev = [_coord_asociacion(c) for c in prev_val]
    pos_curr = [_coord_asociacion(c) for c in curr_val]

    parejas: list[tuple[float, int, int, float, float]] = []
    for ip, (xp, yp) in enumerate(pos_prev):
        for ic, (xc, yc) in enumerate(pos_curr):
            dx = xc - xp
            dy = yc - yp
            dist = math.hypot(dx, dy)
            if dist <= radio_max:
                parejas.append((dist, ip, ic, dx, dy))

    parejas.sort(key=lambda t: t[0])
    usados_prev: set[int] = set()
    usados_curr: set[int] = set()
    emparejamientos: list[tuple[Candidato, Candidato, float, float]] = []

    for _, ip, ic, dx, dy in parejas:
        if ip in usados_prev or ic in usados_curr:
            continue
        usados_prev.add(ip)
        usados_curr.add(ic)
        emparejamientos.append((prev_val[ip], curr_val[ic], dx, dy))
    return emparejamientos


def _predecir_posicion(historial: list[tuple[float, float]]) -> tuple[float, float] | None:
    if len(historial) < 2:
        return None
    n = min(4, len(historial) - 1)
    dxs = [historial[i][0] - historial[i - 1][0] for i in range(-n, 0)]
    dys = [historial[i][1] - historial[i - 1][1] for i in range(-n, 0)]
    return historial[-1][0] + float(np.median(dxs)), historial[-1][1] + float(np.median(dys))


def clasificar_frame(
    candidatos: list[Candidato],
    emparejamientos: list[tuple[Candidato, Candidato, float, float]],
    historial_satelite: list[tuple[float, float]],
    camara: str,
) -> Candidato | None:
    validos = [c for c in candidatos if not c.es_laser and c.clase != "laser"]
    for c in validos:
        c.clase = "estrella"

    if not validos:
        return None

    min_residuo = 0.45 if camara == "RASA" else 1.2
    pred = _predecir_posicion(historial_satelite)
    tol_pred = 6.0 if camara == "RASA" else 25.0

    elegido: Candidato | None = None

    # 1) Movimiento inter-fotograma con >= 3 pares (estimación global robusta del campo estelar).
    if len(emparejamientos) >= 3:
        dxs = np.array([e[2] for e in emparejamientos], dtype=np.float64)
        dys = np.array([e[3] for e in emparejamientos], dtype=np.float64)
        dx_med = float(np.median(dxs))
        dy_med = float(np.median(dys))
        residuos = np.hypot(dxs - dx_med, dys - dy_med)
        mad_res = 1.4826 * float(np.median(np.abs(residuos - float(np.median(residuos)))))
        umbral_mov = max(min_residuo, 3.0 * max(mad_res, 0.15))

        atipicos = [
            (float(residuos[i]), emparejamientos[i][1])
            for i in range(len(emparejamientos))
            if residuos[i] > umbral_mov
        ]
        if atipicos:
            if pred is not None:
                cerca_pred = [
                    (math.hypot(_coord_asociacion(c)[0] - pred[0], _coord_asociacion(c)[1] - pred[1]), c)
                    for _, c in atipicos
                ]
                cerca_pred.sort(key=lambda t: t[0])
                if cerca_pred[0][0] <= tol_pred:
                    elegido = cerca_pred[0][1]
            if elegido is None:
                # Si hay varios atípicos sin historial, prioriza no saturados y mayor residuo.
                atipicos.sort(key=lambda t: (t[1].saturated, -t[0]))
                elegido = atipicos[0][1]

    # 2) Caso intermedio con exactamente 2 pares (frecuente en 585MC: 1 estrella + 1 satélite).
    elif len(emparejamientos) == 2:
        (_, c0, dx0, dy0), (_, c1, dx1, dy1) = emparejamientos
        diff = math.hypot(dx0 - dx1, dy0 - dy1)
        if diff > min_residuo:
            if pred is not None:
                d0 = math.hypot(_coord_asociacion(c0)[0] - pred[0], _coord_asociacion(c0)[1] - pred[1])
                d1 = math.hypot(_coord_asociacion(c1)[0] - pred[0], _coord_asociacion(c1)[1] - pred[1])
                if min(d0, d1) <= tol_pred:
                    elegido = c0 if d0 <= d1 else c1
            if elegido is None:
                m0 = math.hypot(dx0, dy0)
                m1 = math.hypot(dx1, dy1)
                if abs(m0 - m1) > min_residuo:
                    elegido = c0 if m0 > m1 else c1
                elif c0.saturated != c1.saturated:
                    elegido = c1 if c0.saturated else c0

    # 3) Sin suficientes pares (primer fotograma o 585MC con 0-1 objetos): historial o elongación.
    if elegido is None and pred is not None:
        cerca = [
            (math.hypot(_coord_asociacion(c)[0] - pred[0], _coord_asociacion(c)[1] - pred[1]), c)
            for c in validos
        ]
        cerca.sort(key=lambda t: t[0])
        if cerca[0][0] <= tol_pred:
            elegido = cerca[0][1]

    if elegido is None and len(validos) >= 3:
        elongs = np.array([c.elongation for c in validos], dtype=np.float64)
        e_med = float(np.median(elongs))
        if e_med > 2.0:
            # Montura siguiendo al satélite: las estrellas son trazos paralelos, el satélite es puntual.
            puntuales = [c for c in validos if c.elongation < min(1.6, 0.65 * e_med)]
            if puntuales:
                puntuales.sort(key=lambda c: (c.saturated, c.elongation))
                elegido = puntuales[0]
        else:
            # Montura siguiendo estrellas: estrellas puntuales, satélite alargado (si es rápido).
            alargados = [c for c in validos if c.elongation > max(2.2, 2.0 * e_med)]
            if alargados:
                alargados.sort(key=lambda c: (c.saturated, -c.elongation))
                elegido = alargados[0]

    if elegido is not None:
        elegido.clase = "satelite"
    return elegido


@dataclass
class Pista:
    """Hipótesis de satélite. `vel` es relativa al desplazamiento del campo estelar."""
    pos: tuple[float, float]
    vel: tuple[float, float] | None = None
    aciertos: int = 1
    fallos: int = 0
    suma: tuple[float, float] = (0.0, 0.0)  # desplazamiento relativo acumulado
    pasos: int = 0


def clasificar_con_confirmacion(
    candidatos: list[Candidato],
    emparejamientos: list[tuple[Candidato, Candidato, float, float]],
    pistas: list[Pista],
    camara: str,
    m_confirmar: int = 4,
) -> Candidato | None:
    validos = [c for c in candidatos if not c.es_laser and c.clase != "laser"]
    for c in validos:
        c.clase = "estrella"

    min_mov = 0.45 if camara == "RASA" else 1.2
    tol = 2.0 if camara == "RASA" else 15.0

    campo = (0.0, 0.0)
    umbral_mov = min_mov
    if len(emparejamientos) >= 3:
        d = np.array([(e[2], e[3]) for e in emparejamientos])
        campo = tuple(np.median(d, axis=0))
        res = np.hypot(*(d - campo).T)
        umbral_mov = max(min_mov, 3.0 * 1.4826 * float(np.median(np.abs(res - np.median(res)))))

    usados: set[int] = set()
    elegido_por_pista: list[tuple[Pista, Candidato]] = []
    for p in sorted(pistas, key=lambda p: -p.aciertos):
        v = p.vel or (0.0, 0.0)
        px, py = p.pos[0] + campo[0] + v[0], p.pos[1] + campo[1] + v[1]
        libres = [(math.dist((px, py), _coord_asociacion(c)), i) for i, c in enumerate(validos) if i not in usados]
        d_min, i = min(libres, default=(math.inf, -1))
        if d_min <= tol:
            c = validos[i]
            q = _coord_asociacion(c)
            n = p.fallos + 1
            p.suma = (p.suma[0] + q[0] - p.pos[0] - n * campo[0] + p.fallos * campo[0],
                      p.suma[1] + q[1] - p.pos[1] - n * campo[1] + p.fallos * campo[1])
            p.pasos += n
            p.vel = (p.suma[0] / p.pasos, p.suma[1] / p.pasos)
            p.pos, p.aciertos, p.fallos = q, p.aciertos + 1, 0
            usados.add(i)
            elegido_por_pista.append((p, c))
        else:
            p.pos, p.fallos = (px, py), p.fallos + 1
    pistas[:] = [p for p in pistas if p.fallos <= 1]

    # Nuevas hipótesis: parejas cuyo movimiento difiere del campo (o todo, si casi no hay campo).
    for prev, curr, dx, dy in emparejamientos:
        if any(curr is validos[i] for i in usados):
            continue
        rel = (dx - campo[0], dy - campo[1])
        if len(emparejamientos) >= 3 and math.hypot(*rel) <= umbral_mov:
            continue
        pistas.append(Pista(pos=_coord_asociacion(curr), vel=rel, aciertos=2, suma=rel, pasos=1))

    solitario = len(validos) == 1 and len(emparejamientos) <= 1
    if solitario and not usados and not any(p.pos == _coord_asociacion(validos[0]) for p in pistas):
        pistas.append(Pista(pos=_coord_asociacion(validos[0])))

    confirmadas = [
        (p, c) for p, c in elegido_por_pista
        if p.aciertos >= m_confirmar and p.vel is not None and math.hypot(*p.vel) > umbral_mov
    ]
    if not confirmadas:
        return None
    elegido = max(confirmadas, key=lambda t: (t[0].aciertos, t[1].flujo))[1]
    elegido.clase = "satelite"
    return elegido


# ==============================================================================
# Evaluación, métricas contra ground_truth.json y reporte
# ==============================================================================

def _resumen_errores(errs_px: list[float], escala: float) -> dict[str, float | int]:
    if not errs_px:
        return {"n": 0}
    arr = np.asarray(errs_px, dtype=np.float64)
    return {
        "n": int(arr.size),
        "mean_px": float(arr.mean()),
        "median_px": float(np.median(arr)),
        "p95_px": float(np.percentile(arr, 95)),
        "rms_px": float(math.sqrt(float((arr * arr).mean()))),
        "max_px": float(arr.max()),
        "mean_arcsec": float(arr.mean() * escala),
        "median_arcsec": float(np.median(arr) * escala),
        "p95_arcsec": float(np.percentile(arr, 95) * escala),
        "rms_arcsec": float(math.sqrt(float((arr * arr).mean())) * escala),
        "max_arcsec": float(arr.max() * escala),
    }


def evaluar_contra_ground_truth(
    resultados: list[ResultadoFrame],
    ground_truth: dict,
    escala_arcsec_px: float,
) -> dict:
    frames_gt = ground_truth.get("frames", [])
    mapa_gt_file = {f["file"]: f for f in frames_gt if "file" in f}
    fwhm_gt = float(ground_truth.get("fwhm_px", 2.0))
    radio_match = min(40.0, max(4.0, fwhm_gt))

    tecnicas = ("umbral", "cog", "win", "gauss2d")
    errores_todos: dict[str, list[float]] = {t: [] for t in tecnicas}
    errores_sat: dict[str, list[float]] = {t: [] for t in tecnicas}
    errores_est: dict[str, list[float]] = {t: [] for t in tecnicas}

    sat_global_diffs: list[int] = []
    sat_global_exactos = 0
    sat_local_cm = {"tp": 0, "tn": 0, "fp": 0, "fn": 0}
    det_cm = {"tp": 0, "fp": 0, "fn": 0}
    cls_sat_cm = {"tp": 0, "tn": 0, "fp": 0, "fn": 0}

    for res in resultados:
        f_gt = mapa_gt_file.get(res.archivo)
        if f_gt is None and res.indice < len(frames_gt):
            f_gt = frames_gt[res.indice]
        if f_gt is None:
            continue

        # Saturación global
        sat_gt = int(f_gt.get("saturated_pixels", 0))
        diff = abs(res.saturados_global - sat_gt)
        sat_global_diffs.append(diff)
        if diff == 0:
            sat_global_exactos += 1

        # Objetos reales del frame
        estrellas_gt = f_gt.get("stars", [])
        sat_gt_obj = f_gt.get("satellite")
        gt_objs: list[tuple[str, float, float, bool]] = [
            ("estrella", float(s["x"]), float(s["y"]), bool(s.get("saturated", False)))
            for s in estrellas_gt
        ]
        if sat_gt_obj is not None:
            gt_objs.append(("satelite", float(sat_gt_obj["x"]), float(sat_gt_obj["y"]), False))

        cands_val = [c for c in res.candidatos if not c.es_laser and c.clase != "laser"]

        # Emparejamiento 1-a-1 candidato <-> objeto GT usando win/cog/umbral
        parejas: list[tuple[float, int, int]] = []
        for ic, cand in enumerate(cands_val):
            cx, cy = _coord_asociacion(cand)
            for ig, (_, gx, gy, _) in enumerate(gt_objs):
                d = math.hypot(cx - gx, cy - gy)
                if d <= radio_match:
                    parejas.append((d, ic, ig))
        parejas.sort(key=lambda t: t[0])

        usados_c: set[int] = set()
        usados_g: set[int] = set()
        cand_sat_pred = next((c for c in cands_val if c.clase == "satelite"), None)
        sat_acertado = False

        for _, ic, ig in parejas:
            if ic in usados_c or ig in usados_g:
                continue
            usados_c.add(ic)
            usados_g.add(ig)

            cand = cands_val[ic]
            tipo, gx, gy, sat_esperada = gt_objs[ig]

            for tec in tecnicas:
                if tec in cand.centroides_raw:
                    cx_t, cy_t = cand.centroides_raw[tec]
                    err = math.hypot(cx_t - gx, cy_t - gy)
                    errores_todos[tec].append(err)
                    if tipo == "satelite":
                        errores_sat[tec].append(err)
                    else:
                        errores_est[tec].append(err)

            if tipo == "estrella":
                if cand.saturated and sat_esperada:
                    sat_local_cm["tp"] += 1
                elif not cand.saturated and not sat_esperada:
                    sat_local_cm["tn"] += 1
                elif cand.saturated and not sat_esperada:
                    sat_local_cm["fp"] += 1
                else:
                    sat_local_cm["fn"] += 1
            elif tipo == "satelite" and cand is cand_sat_pred:
                sat_acertado = True

        det_cm["tp"] += len(usados_g)
        det_cm["fp"] += len(cands_val) - len(usados_c)
        det_cm["fn"] += len(gt_objs) - len(usados_g)

        if sat_gt_obj is not None:
            if sat_acertado:
                cls_sat_cm["tp"] += 1
            elif cand_sat_pred is not None:
                cls_sat_cm["fp"] += 1
                cls_sat_cm["fn"] += 1
            else:
                cls_sat_cm["fn"] += 1
        else:
            if cand_sat_pred is None:
                cls_sat_cm["tn"] += 1
            else:
                cls_sat_cm["fp"] += 1

    return {
        "frames_evaluados": len(sat_global_diffs),
        "radio_match_px": radio_match,
        "saturacion_global": {
            "exactos": sat_global_exactos,
            "total": len(sat_global_diffs),
            "mae_px": float(np.mean(sat_global_diffs)) if sat_global_diffs else 0.0,
            "max_diff_px": int(max(sat_global_diffs)) if sat_global_diffs else 0,
        },
        "saturacion_local": sat_local_cm,
        "deteccion": det_cm,
        "clasificacion_satelite": cls_sat_cm,
        "errores_todos": {t: _resumen_errores(errores_todos[t], escala_arcsec_px) for t in tecnicas},
        "errores_satelite": {t: _resumen_errores(errores_sat[t], escala_arcsec_px) for t in tecnicas},
        "errores_estrellas": {t: _resumen_errores(errores_est[t], escala_arcsec_px) for t in tecnicas},
    }


def imprimir_resumen_experimento(
    resultados: list[ResultadoFrame],
    metricas_gt: dict | None,
) -> None:
    if not resultados:
        print("Sin fotogramas procesados.")
        return

    n_frames = len(resultados)
    n_cands = sum(len(r.candidatos) for r in resultados)
    n_laser = sum(sum(1 for c in r.candidatos if c.es_laser or c.clase == "laser") for r in resultados)
    n_sat_cls = sum(sum(1 for c in r.candidatos if c.clase == "satelite") for r in resultados)
    sat_glob = [r.saturados_global for r in resultados]

    print(f"=== Resumen ({n_frames} fotogramas) ===")
    print(
        f"Candidatos totales: {n_cands} | marcados láser: {n_laser} | "
        f"frames con satélite clasificado: {n_sat_cls}/{n_frames}"
    )
    print(
        f"Saturación global (raw >= 255): min={min(sat_glob)}, "
        f"mediana={np.median(sat_glob):.1f}, max={max(sat_glob)}"
    )

    if metricas_gt is not None:
        sg = metricas_gt["saturacion_global"]
        sl = metricas_gt["saturacion_local"]
        det = metricas_gt["deteccion"]
        cls = metricas_gt["clasificacion_satelite"]

        print("\n--- Saturación (vs ground_truth.json) ---")
        print(
            f"Global: {sg['exactos']}/{sg['total']} exactos | "
            f"MAE={sg['mae_px']:.2f} px | max_diff={sg['max_diff_px']} px"
        )
        print(
            f"Local (estrellas): TP={sl['tp']} TN={sl['tn']} FP={sl['fp']} FN={sl['fn']}"
        )

        print("\n--- Detección y clasificación (vs ground_truth.json) ---")
        print(f"Detección (radio={metricas_gt['radio_match_px']:.1f} px): TP={det['tp']} FP={det['fp']} FN={det['fn']}")
        print(f"Satélite: TP={cls['tp']} TN={cls['tn']} FP={cls['fp']} FN={cls['fn']}")

        for titulo, bloque in (
            ("Error de centroide — TODOS", metricas_gt["errores_todos"]),
            ("Error de centroide — SATÉLITE", metricas_gt["errores_satelite"]),
            ("Error de centroide — ESTRELLAS", metricas_gt["errores_estrellas"]),
        ):
            print(f"\n--- {titulo} ---")
            print("| Técnica | N | Media (px) | Mediana (px) | p95 (px) | RMS (px) | Máx (px) | Mediana (\") | p95 (\") |")
            print("| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |")
            for tec, s in bloque.items():
                if s["n"] == 0:
                    print(f"| {tec} | 0 | - | - | - | - | - | - | - |")
                else:
                    print(
                        f"| {tec} | {s['n']} | {s['mean_px']:.3f} | {s['median_px']:.3f} | "
                        f"{s['p95_px']:.3f} | {s['rms_px']:.3f} | {s['max_px']:.3f} | "
                        f"{s['median_arcsec']:.3f} | {s['p95_arcsec']:.3f} |"
                    )

    print("\n--- Coste por fotograma (ms) ---")
    claves = list(resultados[0].tiempos_ms.keys())
    print("| Etapa | Media (ms) | p95 (ms) |")
    print("| --- | ---: | ---: |")
    for clave in claves:
        vals = np.array([r.tiempos_ms.get(clave, 0.0) for r in resultados], dtype=np.float64)
        print(f"| {clave} | {vals.mean():.2f} | {np.percentile(vals, 95):.2f} |")


# ==============================================================================
# Main: orquesta todo el pipeline sobre una carpeta de PNGs
# ==============================================================================

def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="PRUEBA Issue #27 — Pipeline de detección y centroide del satélite"
    )
    parser.add_argument("--dir", type=Path, required=True, help="Carpeta con secuencia PNG (y opcional ground_truth.json)")
    parser.add_argument("--camera", choices=["RASA", "585MC"], default=None, help="Cámara (si no hay ground_truth.json)")
    parser.add_argument("--metodo-fondo", choices=["global", "rejilla"], default="rejilla")
    parser.add_argument("--metodo-deteccion", choices=["blobs", "detect_stars"], default="blobs")
    parser.add_argument("--k", type=float, default=3.5, help="Umbral k*sigma de detección")
    parser.add_argument("--min-pixels", type=int, default=4, help="Mínimo de píxeles por blob")
    parser.add_argument("--binning", type=int, default=1, help="Binning adicional tras preprocesado (ej. 2 o 4 en 585MC)")
    parser.add_argument("--suavizado", type=float, default=0.0, help="Sigma gaussiano previo solo para detectar (0 = sin suavizado)")
    parser.add_argument("--rcog", type=float, default=None, help="Radio CoG (auto según cámara si no se indica)")
    parser.add_argument("--escala", type=float, default=None, help="Escala arcsec/px (si no viene en ground_truth.json)")
    parser.add_argument("--confirmar", action="store_true", help="Exigir movimiento coherente en 4 fotogramas")
    parser.add_argument("--suavizar-rasa", action="store_true", help="RASA: suavizado 0.8 px y k=4")
    parser.add_argument("--laser-lineas", action="store_true", help="585MC: solo es haz lo muy alargado")
    return parser.parse_args()


def main() -> None:
    args = parse_args()

    rutas_png, gt = cargarSecuencia(args.dir)
    if not rutas_png:
        raise FileNotFoundError(f"No hay PNGs en {args.dir}")

    camara = args.camera or (gt["camera"] if gt else "RASA")
    escala = args.escala if args.escala is not None else (gt["scale_arcsec_px"] if gt else (1.9325 if camara == "RASA" else 0.0758))
    rcog = args.rcog if args.rcog is not None else max(3.0, (5.0 if camara == "RASA" else 20.0) / args.binning)
    radio_asoc = (25.0 if camara == "RASA" else 120.0) / args.binning

    if args.suavizar_rasa and camara == "RASA":
        args.suavizado, args.k = 0.8, 4.0
    pistas: list[Pista] = []

    resultados: list[ResultadoFrame] = []
    cands_prev: list[Candidato] = []
    historial_satelite: list[tuple[float, float]] = []

    # 2. Procesar fotograma a fotograma
    for idx, ruta_png in enumerate(rutas_png):
        tiempos: dict[str, float] = {}

        t0 = time.perf_counter()
        img_cruda = leerPngAPelo(ruta_png)

        # --- Etapa 1: Saturación en bruto ---
        t_sat = time.perf_counter()
        sat_global = contar_saturados_global(img_cruda, umbral=255)
        tiempos["saturacion_global_ms"] = (time.perf_counter() - t_sat) * 1000.0

        # --- Etapa 2: Preprocesado específico por cámara ---
        t_pre = time.perf_counter()
        if camara == "585MC":
            img_proc = bayer_sum_2x2(img_cruda)
            factor_coord = 2.0
        else:
            img_proc = img_cruda.astype(np.float32)
            factor_coord = 1.0

        if args.binning > 1:
            img_proc = binning_nxn(img_proc, args.binning)
            factor_coord *= args.binning

        mascara = calcular_mascara_diafragma(img_proc) if camara == "585MC" else None
        tiempos["preproceso_ms"] = (time.perf_counter() - t_pre) * 1000.0

        # --- Etapa 3: Fondo y ruido ---
        t_bg = time.perf_counter()
        if args.metodo_fondo == "global":
            mapa_bg, mapa_sigma = fondo_global_robusto(img_proc, mascara=mascara)
        else:
            mapa_bg, mapa_sigma = fondo_rejilla_celdas(img_proc, tam_celda=128, mascara=mascara)
        tiempos["fondo_ms"] = (time.perf_counter() - t_bg) * 1000.0

        # --- Etapa 4: Detección de candidatos ---
        t_det = time.perf_counter()
        img_det = suavizar_gaussiano(img_proc, args.suavizado) if args.suavizado > 0 else img_proc
        sigma_det = mapa_sigma
        if args.suavizado > 0:  # el umbral debe usar el ruido de la imagen suavizada
            sigma_det = fondo_rejilla_celdas(img_det, tam_celda=128, mascara=mascara)[1]
        if args.metodo_deteccion == "detect_stars":
            candidatos = detectar_picos_detect_stars(img_det, mapa_bg, sigma_det, args.k, mascara=mascara)
        else:
            candidatos = detectar_blobs(
                img_det, mapa_bg, sigma_det, args.k, min_pixels=args.min_pixels, conectividad=8, mascara=mascara
            )
        tiempos["deteccion_ms"] = (time.perf_counter() - t_det) * 1000.0

        # --- Etapa 5: Las 4 técnicas de centroide + saturación local en crudo ---
        t_cent = time.perf_counter()
        for cand in candidatos:
            # Fondo/ruido en la semilla (puedes comparar también `fondo_local_anillo` aquí)
            ix = int(np.clip(round(cand.x_pico), 0, img_proc.shape[1] - 1))
            iy = int(np.clip(round(cand.y_pico), 0, img_proc.shape[0] - 1))
            bg_c = float(mapa_bg[iy, ix])
            sig_c = float(mapa_sigma[iy, ix])

            # 1) Umbral k*sigma
            c1_x, c1_y = centroide_umbral(img_proc, mapa_bg, cand)
            # 2) CoG (2 pasadas)
            c2_x, c2_y, sig_cog = centroide_cog(img_proc, bg_c, sig_c, cand.x_pico, cand.y_pico, rcog=rcog)
            # 3) XWIN / ventana gaussiana
            c3_x, c3_y = centroide_win(img_proc, bg_c, c2_x, c2_y, sig_cog)
            # 4) Ajuste gaussiano 2D
            c4_x, c4_y = centroide_gaussiano_2d(img_proc, bg_c, c2_x, c2_y, radio_parche=int(np.ceil(rcog)))

            # Pasar coordenadas de imagen preprocesada a coordenadas de imagen cruda original
            # Fórmula general (calibracion.md §6.1): x_raw = k * x_k + (k - 1) / 2
            offset_raw = (factor_coord - 1.0) / 2.0
            for nombre, (cx, cy) in [
                ("umbral", (c1_x, c1_y)),
                ("cog", (c2_x, c2_y)),
                ("win", (c3_x, c3_y)),
                ("gauss2d", (c4_x, c4_y)),
            ]:
                if camara == "585MC" and args.binning == 1:
                    cand.centroides_raw[nombre] = gris_a_raw(cx, cy)
                else:
                    cand.centroides_raw[nombre] = (cx * factor_coord + offset_raw, cy * factor_coord + offset_raw)

            cand.fwhm_px = 2.35482 * sig_cog * factor_coord

            # Comprobar saturación EN BRUTO en la caja del objeto mapeada a la imagen cruda
            x0, y0, x1, y1 = cand.bbox_proc
            bbox_raw = (
                int(x0 * factor_coord),
                int(y0 * factor_coord),
                int((x1 + 1) * factor_coord),
                int((y1 + 1) * factor_coord),
            )
            x0_r = max(0, min(bbox_raw[0], img_cruda.shape[1]))
            y0_r = max(0, min(bbox_raw[1], img_cruda.shape[0]))
            x1_r = max(0, min(bbox_raw[2], img_cruda.shape[1]))
            y1_r = max(0, min(bbox_raw[3], img_cruda.shape[0]))
            if x0_r < x1_r and y0_r < y1_r:
                cand.peak_adu_raw = float(img_cruda[y0_r:y1_r, x0_r:x1_r].max())
            cand.saturated = objeto_esta_saturado(img_cruda, bbox_raw, umbral=255)
        tiempos["centroides_ms"] = (time.perf_counter() - t_cent) * 1000.0

        # --- Etapa 6: Rechazo de láser y clasificación satélite vs. estrella ---
        t_cls = time.perf_counter()
        filtrar_haz_laser(candidatos, img_proc.shape, mascara=mascara,
                          solo_lineas=args.laser_lineas and camara == "585MC")
        emparejamientos = asociar_entre_frames(cands_prev, candidatos, radio_max=radio_asoc)
        if args.confirmar:
            sat = clasificar_con_confirmacion(candidatos, emparejamientos, pistas, camara=camara)
        else:
            sat = clasificar_frame(candidatos, emparejamientos, historial_satelite, camara=camara)
        if sat is not None and "win" in sat.centroides_raw:
            historial_satelite.append(sat.centroides_raw["win"])
        tiempos["clasificacion_ms"] = (time.perf_counter() - t_cls) * 1000.0

        tiempos["total_ms"] = (time.perf_counter() - t0) * 1000.0

        resultados.append(
            ResultadoFrame(
                indice=idx,
                archivo=ruta_png.name,
                saturados_global=sat_global,
                candidatos=candidatos,
                tiempos_ms=tiempos,
            )
        )
        cands_prev = candidatos

    # 3. Evaluar frente a ground_truth.json (si es sintética) e imprimir resumen
    metricas_gt = evaluar_contra_ground_truth(resultados, gt, escala) if gt is not None else None
    imprimir_resumen_experimento(resultados, metricas_gt)


if __name__ == "__main__":
    main()