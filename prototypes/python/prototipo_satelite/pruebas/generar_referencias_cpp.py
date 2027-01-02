"""
Valores esperados para los tests de C++ del modo satélite (issue #44), sacados del prototipo.

  python -X utf8 prototypes/python/prototipo_satelite/pruebas/generar_referencias_cpp.py [--salida tests/data/satelite]

Escribe tres ficheros:
  image_ops.json     cada función de libs/core/src/satellite/image_ops.hpp (test UT_SatelliteImageOps)
  detector_rasa.json satelite_orientado.DetectorOrientado, fotograma a fotograma
  detector_585.json  satelite_585.Detector585, fotograma a fotograma

Las imágenes son las muestras PNG de tests/data/sinteticas o escenas definidas por fórmula ('dibujar'), que C++
reconstruye igual (libs/core/tests/satellite_scene.hpp). De cada escena de 8 bits se guarda la suma de sus píxeles, para
distinguir una escena mal reconstruida de un fallo del detector.
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path

import numpy as np
from scipy import ndimage

AQUI = Path(__file__).resolve().parent
REPO = AQUI.parents[3]
sys.path.insert(0, str(AQUI.parent))
import satelite_585 as s585  # noqa: E402
import satelite_estatico as sat  # noqa: E402
import satelite_orientado as so  # noqa: E402

MUESTRA_RASA = "tests/data/sinteticas/rasa_muestra"
MUESTRA_585 = "tests/data/sinteticas/585mc_muestra"
# Diferencia mínima con el umbral (ADU) para exigir a C++ la misma área: muy por encima del error de float32.
MARGEN_UMBRAL = 1e-4


# ------------------------------------------------------------------ escenas por fórmula

def ruido(ancho: int, alto: int, semilla: int) -> np.ndarray:
    """Ruido casi gaussiano de sigma 1: mezcla de bits de 32 bits de (x, y, semilla) y suma de sus 4 bytes."""
    y, x = np.mgrid[:alto, :ancho].astype(np.uint32)
    with np.errstate(over="ignore"):
        h = x * np.uint32(73856093) ^ y * np.uint32(19349663) ^ np.uint32(semilla * 83492791 % 2**32)
        for _ in range(2):
            h = (h ^ (h >> np.uint32(16))) * np.uint32(0x45D9F3B)
        h ^= h >> np.uint32(16)
    suma = sum(((h >> np.uint32(8 * i)) & np.uint32(255)).astype(np.float64) for i in range(4))
    return (suma - 510.0) / 147.8


def sumar_gaussiana(img: np.ndarray, x: float, y: float, amplitud: float, sx: float, sy: float) -> None:
    """Gaussiana evaluada en el centro de cada píxel, en una caja de ±5 sigma."""
    r = math.ceil(5 * max(sx, sy))
    ix, iy = math.floor(x), math.floor(y)
    xa, xb = max(0, ix - r), min(img.shape[1], ix + r + 1)
    ya, yb = max(0, iy - r), min(img.shape[0], iy + r + 1)
    if xa >= xb or ya >= yb:
        return
    yy, xx = np.mgrid[ya:yb, xa:xb].astype(np.float64)
    img[ya:yb, xa:xb] += amplitud * np.exp(-((xx - x) ** 2 / (2 * sx * sx) + (yy - y) ** 2 / (2 * sy * sy)))


def color(mosaico: str | None, factores, ancho: int, alto: int):
    """Factor de color de cada píxel según la fase del mosaico (1 sin mosaico)."""
    if mosaico is None:
        return 1.0
    f = np.empty((alto, ancho))
    for i, letra in enumerate(mosaico):  # "RGGB": píxeles (0,0), (1,0), (0,1) y (1,1)
        f[i // 2::2, i % 2::2] = factores["RGB".index(letra)]
    return f


def dibujar(e: dict) -> np.ndarray:
    """Imagen de una escena. Con 'redondear', uint8; si no, float32. Lo que falta vale cero."""
    w, h = e["ancho"], e["alto"]
    yy, xx = np.mgrid[:h, :w].astype(np.float64)
    gx, gy = e.get("gradiente", (0.0, 0.0))
    mosaico = e.get("mosaico")
    img = (e["base"] + gx * xx + gy * yy) * color(mosaico, e.get("color_base"), w, h)
    objetos = np.zeros((h, w))
    for x, y, amplitud, sx, sy in e.get("fuentes", []):
        sumar_gaussiana(objetos, x, y, amplitud, sx, sy)
    if "estrellas" in e:  # trazos rectos: n gaussianas repartidas a lo largo de (dx, dy)
        t, (cx, cy) = e["trazo"], e.get("campo", (0.0, 0.0))
        for x, y, amplitud in e["estrellas"]:
            for i in range(t["n"]):
                sumar_gaussiana(objetos, x + cx + t["dx"] * i / t["n"], y + cy + t["dy"] * i / t["n"],
                                amplitud / t["n"], t["sigma"], t["sigma"])
    img += objetos * color(mosaico, e.get("color_fuentes"), w, h)
    if e.get("haz"):  # cono que baja desde la punta (x, y) hasta el borde inferior
        z = e["haz"]
        s = z["sigma"] + z["apertura"] * np.maximum(yy - z["y"], 0.0)
        luz = np.where(yy >= z["y"], z["amplitud"] * np.exp(-((xx - z["x"]) ** 2) / (2 * s * s)), 0.0)
        img += luz * color(mosaico, e.get("color_haz"), w, h)
    if e.get("ruido"):
        img += e["ruido"] * ruido(w, h, e.get("semilla", 1))
    for x, y, v in e.get("pixeles", []):
        img[y, x] = v
    if e.get("redondear", True):
        return np.clip(np.rint(img), 0, 255).astype(np.uint8)
    return img.astype(np.float32)


# ------------------------------------------------------------------ utilidades

def r6(v):
    """Redondea a 6 decimales lo que haya dentro (números, tuplas, matrices de numpy)."""
    if v is None or isinstance(v, (bool, np.bool_, str)):
        return bool(v) if isinstance(v, np.bool_) else v
    if isinstance(v, (int, np.integer)):
        return int(v)
    if isinstance(v, (list, tuple, np.ndarray)):
        return [r6(i) for i in v]
    return round(float(v), 6)


def mancha(c: sat.Componente) -> dict:
    return {"x": r6(c.x), "y": r6(c.y), "pico": [c.x_pico, c.y_pico], "area": c.area, "ancho": c.ancho,
            "alto": c.alto, "elongacion": r6(c.elongacion), "flujo": r6(c.flujo), "snr": r6(c.snr)}


def escribir(ruta: Path, datos: dict) -> None:
    """JSON con una línea por elemento de las listas de segundo nivel: se lee bien en un diff y pesa poco."""
    def linea(v):
        return json.dumps(v, ensure_ascii=False, separators=(",", ":"))

    partes = []
    for clave, v in datos.items():
        if isinstance(v, list):
            v = "[\n" + ",\n".join("  " + linea(i) for i in v) + "\n ]"
        elif isinstance(v, dict):
            v = "{\n" + ",\n".join(f"  {linea(k)}: {linea(i)}" for k, i in v.items()) + "\n }"
        else:
            v = linea(v)
        partes.append(f" {linea(clave)}: {v}")
    ruta.write_text("{\n" + ",\n".join(partes) + "\n}\n", encoding="utf-8", newline="\n")
    print(f"{ruta}: {ruta.stat().st_size / 1024:.1f} KB")


# ------------------------------------------------------------------ image_ops

def imagenes_ops() -> dict:
    def png(carpeta, i):
        return {"png": f"{carpeta}/2026-10-28-1924_4-CapObj_{i:04d}.PNG"}

    fuentes = [[60.3, 50.7, 90, 1.2, 1.2], [200.5, 40.25, 60, 3.0, 1.1], [120.0, 100.0, 200, 5.0, 5.0],
               [126.8, 104.1, 70, 1.0, 1.0], [250.1, 148.6, 80, 1.0, 1.0], [2.2, 75.4, 100, 1.5, 1.5]]
    # Una V: dos brazos que se tocan abajo. La etiqueta tiene que ser una sola y contar desde el brazo más alto.
    uve = [[30 + d, 20 + 2 * d, 60, 1.0, 1.0] for d in range(0, 13)] + \
          [[56 - d, 22 + 2 * d, 60, 1.0, 1.0] for d in range(0, 12)]
    escenas = {
        "rasa0": png(MUESTRA_RASA, 0),
        "mc585_0": png(MUESTRA_585, 0),
        # 251 x 157: ni cuadrada ni múltiplo de la celda, con gradiente, para detectar ejes cambiados.
        "fuentes": {"ancho": 251, "alto": 157, "base": 20, "gradiente": [0.05, 0.12], "ruido": 3, "semilla": 3,
                    "fuentes": fuentes, "pixeles": [[180, 120, 150], [30, 140, 130], [31, 141, 130]]},
        "suave": {"ancho": 97, "alto": 140, "base": 10, "gradiente": [0.31, -0.02], "redondear": False,
                  "fuentes": [[40.37, 60.81, 50, 1.7, 1.7], [47.1, 60.2, 20, 1.7, 1.7], [1.3, 138.2, 50, 2.0, 2.0]]},
        "uve": {"ancho": 90, "alto": 64, "base": 20, "ruido": 2, "semilla": 9, "fuentes": uve},
        # Más pequeña que el radio del núcleo gaussiano: el reflejo se repite.
        "mini": {"ancho": 5, "alto": 3, "base": 3, "gradiente": [1.7, 2.3], "redondear": False,
                 "pixeles": [[0, 0, 10], [3, 1, 40], [4, 2, 25], [1, 2, 7]]},
        "mosaico": {"ancho": 61, "alto": 43, "base": 20, "ruido": 3, "semilla": 4, "mosaico": "GRBG",
                    "color_base": [1.06, 1.0, 1.48], "color_fuentes": [1.1, 1.0, 1.0], "color_haz": [0.1, 1.0, 0.2],
                    "fuentes": [[20.5, 12.2, 90, 4.0, 4.0]],
                    "haz": {"x": 35, "y": 18, "amplitud": 60, "sigma": 5, "apertura": 0.1}},
        "constante": {"ancho": 70, "alto": 50, "base": 37, "redondear": False},
    }
    for i in range(5):  # para la mediana temporal: un objeto quieto y otro que se mueve
        escenas[f"serie{i}"] = {"ancho": 80, "alto": 60, "base": 20, "ruido": 4, "semilla": 20 + i,
                                "fuentes": [[40.2, 30.6, 50, 1.2, 1.2], [8 + 15 * i, 12, 120, 1.5, 1.5]]}
    return escenas


def leer(e: dict) -> np.ndarray:
    return (sat.leer_png(REPO / e["png"]) if "png" in e else dibujar(e)).astype(np.float32)


def puntos(forma, n=6) -> list[tuple[int, int]]:
    """Esquinas, bordes e interior."""
    h, w = forma
    return sorted({(int(x), int(y)) for y in np.linspace(0, h - 1, n).round() for x in np.linspace(0, w - 1, n).round()})


def muestras(m: np.ndarray) -> list:
    return [[x, y, r6(m[y, x])] for x, y in puntos(m.shape)]


def margen_manchas(img, cfg, fondo) -> float:
    """Distancia mínima de un píxel al umbral de sat.detectar."""
    f = sat.fondo_y_ruido(img, cfg.tam_celda)[0] if fondo is None else fondo
    suave = ndimage.gaussian_filter(img - f, cfg.sigma_suavizado)
    sigma = np.maximum(sat.fondo_y_ruido(suave, cfg.tam_celda)[1], 0.5)
    return float(np.abs(suave - cfg.k * sigma).min())


def pico_unico(img, c: sat.Componente) -> bool:
    """¿Supera el pico en más de 0,5 ADU a los demás píxeles de su entorno? Si no, el empate lo decide el redondeo."""
    lado = max(c.ancho, c.alto)
    zona = img[max(0, c.y_pico - lado):c.y_pico + lado + 1, max(0, c.x_pico - lado):c.x_pico + lado + 1]
    return bool((zona > img[c.y_pico, c.x_pico] - 0.5).sum() == 1)


def referencias_ops() -> dict:
    escenas = imagenes_ops()
    img = {k: leer(e) for k, e in escenas.items()}
    for k, e in escenas.items():
        if "png" in e or e.get("redondear", True):
            e["suma"] = int(img[k].astype(np.int64).sum())

    estadistica = []
    for k in ("rasa0", "fuentes", "suave", "mini"):
        for umbral in (None, 0, 21):  # máscara: píxeles por encima de 'umbral'
            v = img[k].ravel() if umbral is None else img[k][img[k] > umbral]
            if v.size:
                estadistica.append({"imagen": k, "mascara_mayor_que": umbral, "n": int(v.size),
                                    "mediana": r6(np.median(v)),
                                    "sigma": r6(1.4826 * np.median(np.abs(v - np.median(v)))),
                                    "percentiles": [[p, r6(np.percentile(v, p))] for p in (0, 10, 37.3, 50, 99, 100)]})

    gauss = [{"imagen": k, "sigma": s, "muestras": muestras(ndimage.gaussian_filter(img[k], s))}
             for k, s in (("fuentes", 1.0), ("suave", 1.0), ("suave", 2.0), ("rasa0", 4.0), ("mini", 1.0), ("mini", 2.0))]

    fondos = []
    for k, celda in (("rasa0", 128), ("mc585_0", 48), ("fuentes", 48), ("fuentes", 20), ("suave", 128), ("mini", 2)):
        f, s = sat.fondo_y_ruido(img[k], celda)
        fondos.append({"imagen": k, "celda": celda, "fondo": muestras(f), "sigma": muestras(s)})

    temporal = [{"imagenes": n, "muestras": muestras(sat.mediana_temporal([img[f"serie{i}"] for i in range(n)]))}
                for n in (1, 2, 3, 4, 5)]

    manchas = []
    for k, celda, suavizado, umbral, minimo, cero in (
            ("rasa0", 128, 1.0, 5.0, 4, False), ("mc585_0", 48, 1.0, 5.0, 8, False), ("fuentes", 48, 1.0, 5.0, 4, False),
            ("fuentes", 48, 1.0, 5.0, 1, False), ("fuentes", 48, 2.0, 8.0, 4, False), ("fuentes", 128, 1.0, 5.0, 4, True),
            ("suave", 24, 1.0, 5.0, 4, False), ("uve", 48, 1.0, 5.0, 4, False), ("constante", 20, 1.0, 5.0, 4, False)):
        cfg = sat.Config(tam_celda=celda, sigma_suavizado=suavizado, k=umbral, min_area=minimo)
        fondo = np.full_like(img[k], 25.0) if cero else None  # fondo dado, distinto del que calcularía la función
        margen = margen_manchas(img[k], cfg, fondo)
        assert margen > MARGEN_UMBRAL, f"{k}: un píxel está a {margen:.1e} del umbral; cambia la escena"
        lista = sat.detectar(img[k], cfg, fondo=fondo)
        manchas.append({"imagen": k, "celda": celda, "suavizado": suavizado, "k": umbral, "min_area": minimo,
                        "fondo_dado": 25.0 if cero else None,
                        "manchas": [{**mancha(c), "pico_unico": pico_unico(img[k], c)} for c in lista]})

    centroides = []
    for k, x, y, radio, sigma in (
            ("suave", 40, 61, 5, 1.0), ("suave", 41.5, 59.5, 5, 1.25), ("suave", 40, 61, 9, 2.25), ("suave", 47, 60, 5, 1.0),
            ("suave", 1, 138, 5, 1.25), ("suave", 43.6, 60.4, 5, 1.0), ("suave", 80, 20, 5, 1.0),
            ("fuentes", 60, 51, 5, 1.0), ("fuentes", 200, 40, 7, 1.75), ("fuentes", 120, 100, 15, 3.75),
            ("fuentes", 250, 149, 5, 1.0), ("fuentes", 2, 75, 5, 1.25), ("rasa0", 255, 256, 5, 1.0)):
        resta = img[k] - sat.fondo_y_ruido(img[k], 48)[0]
        cog = sat.centroide_cog(resta, x, y, radio)
        # La ventana se pide desde la misma semilla que cog, para que un error de cog no arrastre a la otra.
        centroides.append({"imagen": k, "celda": 48, "semilla": [x, y], "radio": radio, "sigma": sigma,
                           "cog": r6(cog), "ventana": r6(sat.centroide_ventana(resta, x, y, sigma))})
    # Un plano inclinado sin objeto hace que la ventana se aleje de la semilla: tiene que devolverla.
    escenas["rampa"] = {"ancho": 64, "alto": 64, "base": -900, "gradiente": [30, 0], "redondear": False}
    rampa = leer(escenas["rampa"])
    centroides.append({"imagen": "rampa", "celda": None, "semilla": [30.2, 31.4], "radio": 5, "sigma": 3.0,
                       "cog": r6(sat.centroide_cog(rampa, 30.2, 31.4, 5)),
                       "ventana": r6(sat.centroide_ventana(rampa, 30.2, 31.4, 3.0))})
    return {"generador": "prototypes/python/prototipo_satelite/pruebas/generar_referencias_cpp.py", "imagenes": escenas,
            "estadistica": estadistica, "gaussiano": gauss, "fondo_y_ruido": fondos, "mediana_temporal": temporal,
            "manchas": manchas, "centroides": centroides}


# ------------------------------------------------------------------ secuencias

def secuencia_rasa(**kw) -> dict:
    rng = np.random.default_rng(5)
    estrellas = [[round(float(x), 2), round(float(y), 2), round(float(a), 1)] for x, y, a in
                 zip(rng.uniform(-900, 1000, 130), rng.uniform(-100, 1100, 130), rng.uniform(250, 1500, 130))]
    n = kw.get("n", 10)
    comun = {"ancho": 900, "alto": 800, "base": 20, "ruido": 4, "estrellas": estrellas,
             "trazo": {"dx": 22, "dy": -8, "n": 12, "sigma": 0.7}, "haz": kw.get("haz"),
             "pixeles": kw.get("pixeles", [])}
    campo, fotogramas = np.zeros(2), []
    for i in range(n):
        if i:
            campo = campo + (60.0, -22.0) + (np.array([90.0, 70.0]) if i == kw.get("maniobra") else 0.0)
        s = kw["satelite"](i)
        fotogramas.append({"semilla": 100 * kw["semilla"] + i, "campo": campo.tolist(),
                           "fuentes": [] if s is None else [[*(round(v, 3) for v in s[:2]), *s[2:]]]})
    return {"comun": comun, "fotogramas": fotogramas}


def movil(x, y, amplitud=90.0, sigma=0.8, vx=0.4, vy=-0.2, ausente=(), salto=None):
    """Satélite de la escena: función fotograma -> [x, y, amplitud, sx, sy] o None."""
    def f(i):
        if i in ausente:
            return None
        xx, yy = (salto[1], salto[2]) if salto and i >= salto[0] else (x, y)
        return [xx + vx * i, yy + vy * i, amplitud, sigma, sigma]
    return f


def escenas_rasa() -> list[dict]:
    haz = {"x": 458, "y": 380, "amplitud": 150, "sigma": 6, "apertura": 0.03}
    flojo = {**haz, "amplitud": 60}
    nada = lambda i: None  # noqa: E731
    caso = lambda nombre, **kw: {"nombre": nombre, **secuencia_rasa(semilla=len(nombre), **kw)}  # noqa: E731
    return [
        caso("sin_haz", satelite=movil(462.3, 337.6)),
        caso("haz_cerca", satelite=movil(448.3, 335.6), haz=haz),
        caso("haz_dentro", satelite=movil(458.4, 510.3, 180.0, vx=0.1, vy=0.1), haz=flojo),
        caso("haz_punta", satelite=movil(458, 380, 180.0, vx=0.0, vy=0.0), haz=flojo),
        caso("punta_preferida", satelite=movil(460, 374, 180.0, vx=0.0, vy=0.0), haz=flojo,
             pixeles=[[x, y, 120] for x in (440, 441) for y in (352, 353, 354)], n=6),
        caso("saturado", satelite=movil(470.3, 300.6, 700.0, 6.0)),
        caso("sin_satelite", satelite=nada, haz=haz),
        caso("maniobra", satelite=movil(462.3, 337.6), maniobra=6, n=12),
        caso("perdida_y_readquisicion", satelite=movil(430.3, 337.6, ausente=range(6, 15), salto=(15, 520.4, 300.2)),
             n=20),
        caso("caliente", satelite=nada, pixeles=[[455, 352, 200], [456, 352, 190], [455, 353, 180], [456, 353, 170]],
             n=7),
    ]


def config_rasa(**kw) -> tuple[sat.Config, dict]:
    datos = {"centro_busqueda": [450.0, 350.0], "semilado_roi": 250, "radio_busqueda": 250.0, **kw}
    return sat.Config(centro_busqueda=tuple(datos["centro_busqueda"]), semilado_roi=datos["semilado_roi"],
                      radio_busqueda=datos["radio_busqueda"]), datos


def fotogramas_de(s: dict):
    """(escena del fotograma o {'png': ruta}, imagen)."""
    if "png" in s:
        for p in sat.listar_png(REPO / s["png"]):
            yield {"png": p.name}, sat.leer_png(p)
    else:
        for f in s["fotogramas"]:
            yield dict(f), dibujar({**s["comun"], **f})


def seguir_rasa(s: dict, cfg_kw: dict, calientes=()) -> dict:
    cfg, datos = config_rasa(**cfg_kw)
    det = so.DetectorOrientado(cfg, [tuple(p) for p in calientes])
    salida = []
    for escena, img in fotogramas_de(s):
        det.ultima_imagen = None
        r = det.procesar(img)
        e = {"estado": r.estado, "candidata": r.medida_nueva, "xy": r6((r.x, r.y)) if r.x is not None else None,
             "snr": r6(r.snr), "saturado": r.saturado, "haz_visto": r.haz_visto, "campo": r6(r.desplazamiento_campo),
             "brillantes": len(det.brillantes_previas), "dudoso": any("dudoso" in a for a in r.avisos)}
        if det.ultima_imagen is not None:  # valores intermedios, recalculados con las funciones del prototipo
            quieta, x0, y0, manchas = det.ultima_imagen
            haz = so.mascara_haz(quieta)
            activo = haz.sum() >= so.AREA_HAZ
            punta = so.punta_haz(quieta, haz)
            e |= {"fondo_centro": r6(sat.fondo_y_ruido(quieta, cfg.tam_celda)[0][quieta.shape[0] // 2, quieta.shape[1] // 2]),
                  "area_haz": int(haz.sum()),
                  "eje_haz": r6(so.fondo_del_haz(quieta, haz)[1]) if activo else None,
                  "punta": None if punta is None else r6((punta[0] + x0, punta[1] + y0)),
                  "compactos": [[r6(c.x), r6(c.y), c.area, r6(c.snr)] for c in manchas if c.clase == "compacto"],
                  "elegido": r6(det.posicion) if r.snr is not None else None}
        salida.append({**escena, "suma": int(img.astype(np.int64).sum()), "esperado": e})
    cabecera = {k: v for k, v in s.items() if k != "fotogramas"}
    return {**cabecera, "config": datos, "calientes": [list(p) for p in calientes], "fotogramas": salida}


def escenas_585() -> list[dict]:
    blanco, laser = [1.10, 1.0, 1.0], [0.10, 1.0, 0.20]
    haz = {"x": 660, "y": 560, "amplitud": 60, "sigma": 40, "apertura": 0.15}

    def caso(nombre, satelite, haz=None, color_haz=laser, n=7):
        fot = []
        for i in range(n):
            s = satelite(i)
            fot.append({"semilla": 100 * len(nombre) + i,
                        "fuentes": [] if s is None else [[*(round(v, 3) for v in s[:2]), *s[2:]]]})
        return {"nombre": nombre, "comun": {"ancho": 1280, "alto": 960, "base": 20, "ruido": 3, "mosaico": "RGGB",
                                            "color_base": [1.06, 1.0, 1.48], "color_fuentes": blanco,
                                            "color_haz": color_haz, "haz": haz}, "fotogramas": fot}

    def s(x, y, amplitud=60.0, **kw):
        return movil(x, y, amplitud, 15.0, kw.pop("vx", 2.0), kw.pop("vy", -1.0), **kw)
    return [
        caso("sin_haz", s(600.3, 470.6)),
        caso("haz_lejos", s(520.3, 420.6), haz),
        caso("haz_dentro", s(660.0, 700.0, vx=0.5, vy=0.0), haz, [0.25, 1.0, 0.32]),
        caso("haz_punta", s(660.0, 560.0, vx=0.0, vy=0.0), haz, [0.05, 1.0, 0.05]),
        caso("color_fuera_de_rango", s(520.3, 420.6), haz, [0.60, 1.0, 0.70]),
        caso("saturado", s(600.3, 470.6, 600.0)),
        caso("sin_satelite", lambda i: None, haz),
        caso("perdida_y_readquisicion", s(600.3, 470.6, ausente=range(5, 9), salto=(9, 760.5, 380.3)), n=14),
    ]


def seguir_585(s: dict) -> dict:
    cfg = s585.Config585()
    det = s585.Detector585(cfg)
    actual = []
    original = s585.centroide_actual

    def espia(raw, x, y, radio, *resto):
        sal = original(raw, x, y, radio, *resto)
        actual[:] = [(x, y), radio, sal[1]]
        return sal

    s585.centroide_actual = espia
    try:
        salida = []
        for escena, img in fotogramas_de(s):
            det.ultima, det.color_laser = None, None
            actual.clear()
            r = det.procesar(img)
            e = {"estado": r.estado, "candidata": r.medida_nueva, "xy": r6((r.x, r.y)) if r.x is not None else None,
                 "snr": r6(r.snr), "saturado": r.saturado, "haz_visto": r.haz_visto, "haz_xy": r6(r.haz_xy),
                 "en_haz": r.en_haz, "dudoso": bool(r.avisos)}
            if det.ultima is not None:
                rgb, haz, compactos = det.ultima
                campo = s585.mascara_campo(rgb.shape[1:], cfg)
                e |= {"fondo_rgb": r6(np.median(rgb[:, campo], axis=1)), "color_laser": r6(det.color_laser),
                      "area_haz": int(haz.sum()),
                      "compactos": [[r6(c.x), r6(c.y), c.area, r6(c.snr)] for c in compactos]}
            if actual:
                e |= {"estimada": r6(actual[0]), "radio": actual[1], "snr_actual": r6(actual[2])}
            salida.append({**escena, "suma": int(img.astype(np.int64).sum()), "esperado": e})
    finally:
        s585.centroide_actual = original
    return {**{k: v for k, v in s.items() if k != "fotogramas"}, "fotogramas": salida}


# Lo que tiene que pasar en cada serie para que sirva de prueba; si el prototipo no lo hace, la escena está mal.
def comprobar(series: dict, exigido: dict) -> None:
    for nombre, condicion in exigido.items():
        f = [x["esperado"] for x in series[nombre]["fotogramas"]]
        assert condicion(f), f"la serie {nombre} no ejercita lo que dice: {[x['estado'] for x in f]}"


def main() -> None:
    ap = argparse.ArgumentParser(description="Valores de referencia del prototipo para los tests de C++.")
    ap.add_argument("--salida", type=Path, default=REPO / "tests" / "data" / "satelite")
    args = ap.parse_args()
    args.salida.mkdir(parents=True, exist_ok=True)
    escribir(args.salida / "image_ops.json", referencias_ops())

    # En las muestras de 512x512 el centro por defecto (3060, 2110) cae fuera. Con semilado 100 queda sitio alrededor
    # para medir el movimiento de las estrellas, que en estas muestras están quietas.
    rasa = [seguir_rasa({"nombre": "muestra", "png": MUESTRA_RASA}, {"centro_busqueda": [256.0, 256.0], "semilado_roi": 100}),
            seguir_rasa({"nombre": "muestra_entera", "png": MUESTRA_RASA}, {"centro_busqueda": [256.0, 256.0], "semilado_roi": 500})]
    calientes = [(x, y) for x in (455, 456) for y in (352, 353)]
    for e in escenas_rasa():
        rasa.append(seguir_rasa(e, {}, calientes if e["nombre"] == "caliente" else ()))
    mc585 = [seguir_585({"nombre": "muestra", "png": MUESTRA_585})] + [seguir_585(e) for e in escenas_585()]

    def hay(campo):
        return lambda f: any(x.get(campo) for x in f)

    def sigue(campo):  # confirma y acaba siguiendo, con 'campo' activo en todos los fotogramas medidos
        return lambda f: all(x["candidata"] and x[campo] for x in f[2:]) and f[-1]["estado"] == "siguiendo"

    def se_pierde(f):  # se pierde, vuelve a confirmar y acaba siguiendo otro objeto
        return hay("dudoso")(f) and not f[-5]["candidata"] and f[-1]["estado"] == "siguiendo" \
            and math.dist(f[4]["xy"], f[-1]["xy"]) > 50

    nada_confirmado = lambda f: all(x["estado"] != "siguiendo" for x in f)  # noqa: E731
    comprobar({s["nombre"]: s for s in rasa}, {
        "sin_haz": sigue("campo"), "haz_cerca": sigue("haz_visto"), "haz_dentro": sigue("punta"),
        "haz_punta": sigue("punta"), "punta_preferida": sigue("punta"), "saturado": sigue("saturado"),
        "sin_satelite": nada_confirmado, "maniobra": lambda f: f[6]["estado"] == "inestable" and f[-1]["candidata"],
        "perdida_y_readquisicion": se_pierde, "caliente": nada_confirmado})
    comprobar({s["nombre"]: s for s in mc585}, {
        "haz_lejos": sigue("haz_visto"), "haz_dentro": sigue("en_haz"), "haz_punta": sigue("en_haz"),
        "color_fuera_de_rango": lambda f: f[-1]["haz_visto"] and f[-1]["color_laser"] == [0.1, 0.2],
        "saturado": sigue("saturado"), "sin_satelite": nada_confirmado, "perdida_y_readquisicion": se_pierde})
    for nombre, series in (("rasa", rasa), ("585", mc585)):
        for s in series:
            estados = " ".join(f["esperado"]["estado"][:4] + ("*" if f["esperado"]["candidata"] else "")
                               for f in s["fotogramas"])
            print(f"{nombre:5s}{s['nombre']:25s}{estados}")
    escribir(args.salida / "detector_rasa.json", {"series": rasa})
    escribir(args.salida / "detector_585.json", {"series": mc585})


if __name__ == "__main__":
    main()
