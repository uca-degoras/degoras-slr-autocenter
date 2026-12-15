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
import time
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
from PIL import Image


# ==============================================================================
# Estructuras simples para pasar datos entre etapas sin volverse loco con dicts
# ==============================================================================

@dataclass
class Candidato:
    id_local: int
    # Caja en coordenadas de la imagen preprocesada: (x_min, y_min, x_max, y_max)
    bbox_proc: tuple[int, int, int, int]
    # Coordenadas del pico / semilla inicial en imagen preprocesada
    x_pico: float
    y_pico: float
    area: int
    flujo: float
    elongation: float
    angle_deg: float
    # Máscara o lista de píxeles del blob (opcional según método de detección)
    pixeles_yx: tuple[np.ndarray, np.ndarray] | None = None
    # Los 4 centroides a comparar, ya pasados a coordenadas crudas de la imagen original
    centroides_raw: dict[str, tuple[float, float]] = field(default_factory=dict)
    saturated: bool = False
    es_laser: bool = False
    clase: str = "desconocido"  # "satelite" | "estrella" | "laser"


@dataclass
class ResultadoFrame:
    indice: int
    archivo: str
    saturados_global: int
    candidatos: list[Candidato]
    tiempos_ms: dict[str, float]


# ==============================================================================
# 0. Carga de datos
# ==============================================================================

def cargarSecuencia(dir: Path) -> tuple[list[Path], dict | None]:
    # Busca todos los .PNG (y .png) dentro de `dir`, ordenados alfabéticamente por nombre.
    # Mira si existe `dir / "ground_truth.json"`:
    #   - si existe, lo carga con json.load() y lo devuelve;
    #   - si no existe (ej. series reales del 28/10), devuelve None en el segundo elemento.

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

def contar_saturados_global(img_cruda: np.ndarray, nivel_max: int = 255) -> int:
    # Cuenta cuántos píxeles de `img_cruda` valen >= `nivel_max` (ej. 255 en RAW8).
    # Devuelve un entero. Esto luego lo comparas tal cual con `saturated_pixels` de ground_truth.json.
    pass


def objeto_esta_saturado(
    img_cruda: np.ndarray,
    bbox_raw: tuple[int, int, int, int],
    nivel_max: int = 255,
) -> bool:
    # Recorta el rectángulo `bbox_raw = (x0, y0, x1, y1)` sobre `img_cruda`
    # (recuerda hacer clamp a [0, W] y [0, H] para no salirte de los bordes).
    # Si al menos 1 píxel del recorte es >= `nivel_max`, devuelve True; si no, False.
    # Importante: en 585MC esto mira la imagen Bayer original ANTES de sumar 2x2.
    pass


# ==============================================================================
# Etapa 2 — Preprocesado por cámara
# ==============================================================================

def bayer_sum_2x2(img_cruda: np.ndarray) -> np.ndarray:
    # Solo para 585MC (mosaico Bayer RGGB).
    # Coge cada bloque de 2x2 píxeles de `img_cruda` (recortando fila/col si fuera impar)
    # y suma los 4 valores en un solo píxel gris:
    #   gris[y, x] = img[2y, 2x] + img[2y, 2x+1] + img[2y+1, 2x] + img[2y+1, 2x+1]
    # Devuelve matriz float32 de tamaño (H//2, W//2).
    pass


def gris_a_raw(x_grey: float, y_grey: float) -> tuple[float, float]:
    # Convierte un centroide calculado en la imagen `bayer_sum_2x2` (mitad de resolución)
    # a coordenadas de la imagen original cruda:
    #   x_raw = 2.0 * x_grey + 0.5
    #   y_raw = 2.0 * y_grey + 0.5
    # (igual que `dpot::detection::greyToRaw`).
    pass


def binning_nxn(img: np.ndarray, factor: int) -> np.ndarray:
    # Para probar el experimento de binning 2x2 / 4x4 en 585MC (o demostrar por qué falla en RASA).
    # Si `factor <= 1`, devuelve `img` en float32 sin hacer nada.
    # Si `factor > 1`, recorta `img` a múltiplos de `factor` y suma (o promedia) bloques `factor x factor`,
    # devolviendo una matriz más pequeña (H//factor, W//factor).
    # Ojo: si usas esto, al pasar centroides a raw tendrás que multiplicar por `factor` (y ajustar el +0.5).
    pass


def calcular_mascara_diafragma(img_proc: np.ndarray) -> np.ndarray:
    # Replica la idea de `dpot::detection::fieldMask` para la 585MC con diafragma (SFEL).
    # Compara la intensidad de las esquinas oscuras contra la región central para decidir
    # si hay un círculo iluminado o si toda la imagen es cielo abierto (sin diafragma).
    # Si hay diafragma, calcula qué píxeles caen dentro del círculo útil (evitando el borde ruidoso).
    # Devuelve una matriz booleana (H, W): True = zona válida de cielo, False = fuera del diafragma.
    pass


# ==============================================================================
# Etapa 3 — Estimación de fondo y ruido (comparar 2-3 técnicas)
# ==============================================================================

def fondo_global_robusto(
    img: np.ndarray,
    mascara: np.ndarray | None = None,
) -> tuple[np.ndarray, np.ndarray]:
    # Calcula un único fondo `bg` y ruido `sigma` para toda la imagen:
    #   - coge los píxeles donde `mascara` es True (o todos si mascara es None)
    #   - bg = mediana(pixeles)
    #   - sigma = 1.4826 * mediana(|pixeles - bg|)   (MAD_sigma)
    # Para que todas las técnicas devuelvan lo mismo, devuelve dos matrices (H, W)
    # rellenas con `bg` y `sigma` (o si prefieres escalares, adapta la firma, pero así es uniforme).
    pass


def fondo_rejilla_celdas(
    img: np.ndarray,
    tam_celda: int = 128,
    mascara: np.ndarray | None = None,
) -> tuple[np.ndarray, np.ndarray]:
    # Replica `BackgroundGrid` de `dpot`:
    # Divide la imagen en celdas de `tam_celda x tam_celda`.
    # En cada celda (usando solo píxeles válidos de `mascara`), calcula mediana y MAD_sigma,
    # imponiendo un suelo mínimo de ruido (ej. sigma >= 1.0). Si una celda queda vacía, usa la mediana global.
    # Devuelve `mapa_bg` y `mapa_sigma` de tamaño (H, W) (puedes rellenar por bloques o interpolar bilinealmente).
    pass


def fondo_local_anillo(
    img: np.ndarray,
    cx: float,
    cy: float,
    r_int: float,
    r_ext: float,
    mascara: np.ndarray | None = None,
) -> tuple[float, float]:
    # Estima el fondo local alrededor de un candidato concreto `(cx, cy)` (como `measureSpot`).
    # Selecciona píxeles cuya distancia a `(cx, cy)` esté entre `r_int` y `r_ext` (y dentro de `mascara`).
    # Devuelve `(bg_local, sigma_local)` con mediana y MAD de ese anillo.
    pass


# ==============================================================================
# Etapa 4 — Detección de candidatos (umbral k*sigma)
# ==============================================================================

def suavizar_gaussiano(img: np.ndarray, sigma_gauss: float) -> np.ndarray:
    # Opcional: aplica un filtro gaussiano suave (solo para umbralizar/detectar satélites tenues
    # de SNR ~2.8-4.5, NUNCA antes de detectar saturación ni para falsear el centroide si no toca).
    # Si `sigma_gauss <= 0`, devuelve `img` tal cual.
    pass


def detectar_picos_detect_stars(
    img: np.ndarray,
    mapa_bg: np.ndarray,
    mapa_sigma: np.ndarray,
    k: float,
    mascara: np.ndarray | None = None,
) -> list[Candidato]:
    # Replica `dpot::detection::detectStars`:
    # Busca píxeles `(y, x)` dentro de `mascara` que cumplan a la vez:
    #   1) img[y, x] >= mapa_bg[y, x] + k * mapa_sigma[y, x]
    #   2) sea máximo local frente a sus 8 vecinos (vecindad 3x3)
    #   3) al menos 2 de sus 4 vecinos directos (arriba, abajo, izq, der) sean > bg + 3*sigma.
    # Construye un `Candidato` por cada pico (con bbox 5x5 alrededor del pico, flujo local, etc.).
    pass


def detectar_blobs(
    img: np.ndarray,
    mapa_bg: np.ndarray,
    mapa_sigma: np.ndarray,
    k: float,
    min_pixels: int,
    conectividad: int = 8,
    mascara: np.ndarray | None = None,
) -> list[Candidato]:
    # Replica `dpot::detection::findBlobs`:
    # 1) Crea máscara binaria: `(img >= mapa_bg + k * mapa_sigma) & mascara`.
    # 2) Encuentra componentes conexas (con BFS/DFS o union-find en 4 u 8 vecinos, sin depender de nada raro).
    # 3) Descarta componentes con menos de `min_pixels`.
    # 4) Para cada componente calcula:
    #    - `bbox_proc`, `area`, `x_pico, y_pico` (el píxel más brillante del blob)
    #    - `flujo` = suma de `(img - bg)` en los píxeles del blob
    #    - `elongation` y `angle_deg` usando la matriz de covarianza / segundos momentos ponderados por `(img - bg)`:
    #      los autovalores lambda1 >= lambda2 te dan semiejes ~sqrt(lambda1), ~sqrt(lambda2) -> elongación = sqrt(l1/l2)
    #      y el autovector principal te da `angle_deg`.
    # Devuelve la lista de `Candidato` con `pixeles_yx` guardado.
    pass


# ==============================================================================
# Etapa 5 — Las 4 técnicas de centroide subpíxel
# ==============================================================================

def centroide_umbral(
    img: np.ndarray,
    mapa_bg: np.ndarray,
    cand: Candidato,
) -> tuple[float, float]:
    # Técnica 1: Centroide directo por umbral k*sigma.
    # Coge los píxeles del blob (`cand.pixeles_yx`, o una ventana 5x5 alrededor de `(x_pico, y_pico)` si viene de detectStars).
    # Calcula peso `w = max(0, img[y, x] - mapa_bg[y, x])` y devuelve:
    #   cx = sum(x * w) / sum(w),  cy = sum(y * w) / sum(w).
    pass


def centroide_cog(
    img: np.ndarray,
    bg: float,
    sigma: float,
    x0: float,
    y0: float,
    rcog: float,
) -> tuple[float, float, float]:
    # Técnica 2: Centro de gravedad circular en 2 pasadas (estilo `measureSpot` de dpot).
    # Pasada 1: en un círculo de radio `rcog` alrededor de `(x0, y0)`, quédate con píxeles `(I - bg) >= 3*sigma`,
    #           y calcula `(cx, cy)` ponderado por `(I - bg)`.
    # Pasada 2: vuelve a centrar el círculo en ese `(cx, cy)` y repite el cálculo.
    # Calcula también `sigma_cog` a partir de los momentos de segundo orden ponderados dentro del círculo.
    # Devuelve `(cx, cy, sigma_cog)`.
    pass


def centroide_win(
    img: np.ndarray,
    bg: float,
    cx_cog: float,
    cy_cog: float,
    sigma_cog: float,
    max_iter: int = 20,
    tol: float = 1e-4,
) -> tuple[float, float]:
    # Técnica 3: Centroide en ventana gaussiana iterativa XWIN (estilo `measureSpot` de dpot).
    # Empieza en `(ux, uy) = (cx_cog, cy_cog)` con radio de búsqueda `R = ceil(4 * sigma_cog)`.
    # En cada iteración:
    #   - para cada píxel en el disco de radio R alrededor de (ux, uy):
    #     dx = x - ux, dy = y - uy, r2 = dx*dx + dy*dy
    #     w = max(0, img[y,x] - bg) * exp(-r2 / (2 * sigma_cog**2))
    #   - suma los pesos `sw = sum(w)` y desplazamientos `sdx = sum(dx * w)`, `sdy = sum(dy * w)`
    #   - actualiza: `ux += 2 * sdx / sw`, `uy += 2 * sdy / sw`
    # Para cuando el paso `hypot(2*sdx/sw, 2*sdy/sw) < tol` o llegues a `max_iter`.
    # Devuelve `(ux, uy)`.
    pass


def centroide_gaussiano_2d(
    img: np.ndarray,
    bg: float,
    x0: float,
    y0: float,
    radio_parche: int,
) -> tuple[float, float]:
    # Técnica 4: Ajuste gaussiano 2D por mínimos cuadrados no lineales.
    # Recorta un parche cuadrado `(2*radio_parche + 1) x (2*radio_parche + 1)` alrededor de `(x0, y0)`.
    # Ajusta `I(x, y) ~ bg_fit + A * exp(...)` (gaussiana 2D isotrópica o elíptica rotada para trazos),
    # por ejemplo con scipy.optimize.least_squares o un Gauss-Newton propio sencillo en numpy.
    # Devuelve `(cx_fit, cy_fit)` en coordenadas de `img`.
    pass


# ==============================================================================
# Etapa 6 — Clasificación: satélite vs. estrella vs. haz láser
# ==============================================================================

def filtrar_haz_laser(
    candidatos: list[Candidato],
    shape_img: tuple[int, int],
    mascara: np.ndarray | None = None,
) -> list[Candidato]:
    # Recorre `candidatos` y marca `cand.es_laser = True` (y `cand.clase = "laser"`) si parece un haz láser:
    # por ejemplo si tiene elongación altísima + longitud/área enorme, o si su bbox toca el borde
    # de la imagen o el borde del diafragma (`mascara`).
    # Así evitas que el haz genere falsos positivos de satélite.
    pass


def asociar_entre_frames(
    cands_prev: list[Candidato],
    cands_curr: list[Candidato],
    radio_max: float,
) -> list[tuple[Candidato, Candidato, float, float]]:
    # Empareja candidatos válidos (no láser) del frame `t-1` con los del frame `t` por vecino más cercano
    # (sin reutilizar el mismo candidato) siempre que la distancia sea <= `radio_max`.
    # Para cada pareja devuelve `(cand_prev, cand_curr, dx, dy)` donde `dx = x_curr - x_prev`, `dy = y_curr - y_prev`.
    pass


def clasificar_frame(
    candidatos: list[Candidato],
    emparejamientos: list[tuple[Candidato, Candidato, float, float]],
    historial_satelite: list[tuple[float, float]],
    camara: str,
) -> Candidato | None:
    # Decide cuál de los candidatos (no láser) es el satélite y marca `cand.clase = "satelite"` o `"estrella"`.
    # Debe resolver los casos de la guía:
    #   1) Por movimiento inter-fotograma:
    #      - Si hay suficientes emparejamientos (>= 2 o 3 estrellas), calcula el desplazamiento global
    #        del campo estelar `(dx_med, dy_med)` y busca el candidato cuyo movimiento residual
    #        `hypot(dx - dx_med, dy - dy_med)` destaque claramente (y sea consistente con `historial_satelite`).
    #   2) Por elongación intra-fotograma:
    #      - Si la montura sigue estrellas: estrellas redondas (`elongation ~ 1`), satélite alargado.
    #      - Si la montura sigue al satélite: satélite casi redondo y las estrellas son trazos paralelos
    #        con elongación alta y ángulo agrupado.
    #   3) Caso crítico `585MC`:
    #      - Cuando solo haya 0 o 1 estrella en escena, aplica la regla que decidas documentar
    #        (p. ej. si solo hay 1 objeto no saturado/en movimiento respecto al historial, o comparación de flujo/elongación).
    # Devuelve el `Candidato` elegido como satélite, o `None` si el frame no tiene satélite (ej. SNR 0 / reales 28/10).
    pass


# ==============================================================================
# Evaluación, métricas contra ground_truth.json y reporte
# ==============================================================================

def evaluar_contra_ground_truth(
    resultados: list[ResultadoFrame],
    ground_truth: dict,
    escala_arcsec_px: float,
) -> dict:
    # Compara `resultados` frente a `ground_truth["frames"]`:
    #   - Saturación: compara `res.saturados_global` con `frame_gt["saturated_pixels"]`
    #     y `cand.saturated` con `stars[i]["saturated"]`.
    #   - Errores de centroide para las 4 técnicas (`umbral`, `cog`, `win`, `gauss2d`):
    #     empareja estrellas y satélite con su posición real en `ground_truth`,
    #     calcula `error_px = hypot(x - x_gt, y - y_gt)` y `error_arcsec = error_px * escala_arcsec_px`,
    #     y resume media, mediana, p95, RMS y máximo por técnica.
    #   - Tasas FP/FN: tanto en detección de objetos como en clasificación satélite vs. estrella/láser/sin-satélite.
    # Devuelve un diccionario con todas las tablas de métricas listas para imprimir.
    pass


def imprimir_resumen_experimento(
    resultados: list[ResultadoFrame],
    metricas_gt: dict | None,
) -> None:
    # Calcula media y p95 de `tiempos_ms` por etapa (saturacion, preproceso, fondo, deteccion,
    # cada técnica de centroide, clasificacion) y total por fotograma.
    # Imprime por consola las tablas limpias (errores, FP/FN, saturación y ms/fotograma)
    # para poder copiarlas fácil a `docs/experimentos/`.
    pass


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
    return parser.parse_args()


def main() -> None:
    args = parse_args()

    # 1. Cargar lista de PNGs y ground_truth.json (si existe)
    rutas_png, gt = cargarSecuencia(args.dir)
    if not rutas_png:
        raise FileNotFoundError(f"No hay PNGs en {args.dir}")

    # Determinar cámara y escala
    camara = args.camera or (gt["camera"] if gt else "RASA")
    escala = args.escala or (gt["scale_arcsec_px"] if gt else (1.9325 if camara == "RASA" else 0.0758))
    rcog = args.rcog or (5.0 if camara == "RASA" else 20.0)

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
        sat_global = contar_saturados_global(img_cruda, nivel_max=255)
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
        if args.metodo_deteccion == "detect_stars":
            candidatos = detectar_picos_detect_stars(img_det, mapa_bg, mapa_sigma, args.k, mascara=mascara)
        else:
            candidatos = detectar_blobs(
                img_det, mapa_bg, mapa_sigma, args.k, min_pixels=args.min_pixels, conectividad=8, mascara=mascara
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
            # (si factor_coord == 2.0 y sin binning extra, equivale a gris_a_raw)
            offset_raw = 0.5 if camara == "585MC" else 0.0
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

            # Comprobar saturación EN BRUTO en la caja del objeto mapeada a la imagen cruda
            x0, y0, x1, y1 = cand.bbox_proc
            bbox_raw = (
                int(x0 * factor_coord),
                int(y0 * factor_coord),
                int((x1 + 1) * factor_coord),
                int((y1 + 1) * factor_coord),
            )
            cand.saturated = objeto_esta_saturado(img_cruda, bbox_raw, nivel_max=255)
        tiempos["centroides_ms"] = (time.perf_counter() - t_cent) * 1000.0

        # --- Etapa 6: Rechazo de láser y clasificación satélite vs. estrella ---
        t_cls = time.perf_counter()
        filtrar_haz_laser(candidatos, img_proc.shape, mascara=mascara)
        emparejamientos = asociar_entre_frames(cands_prev, candidatos, radio_max=50.0)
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