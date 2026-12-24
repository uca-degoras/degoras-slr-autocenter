"""
PRUEBA (prototipo en Python) - Issue #27.

Versión de la batería data/porculeras (solo RASA) a resolución nativa 6248x4176, para
satelite_estatico.py, y su evaluación contra la verdad terreno.

Se conserva de data/porculeras/README.md: semilla, número de fotogramas, seeing, cielo,
densidad de estrellas, trazo, SNR y velocidad del satélite, SNR del haz, jitter,
probabilidad, apertura y saturación.
Se cambia: resolución nativa; el satélite nace cerca del centro de búsqueda; el campo de
estrellas se DESPLAZA entre fotogramas (la montura sigue al satélite); el haz entra por abajo.

  python prototypes/python/prototipo_satelite/porculeras_rasa.py generar
  python prototypes/python/prototipo_satelite/porculeras_rasa.py evaluar
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image

from satelite_estatico import Config, DetectorSatelite, leer_png, listar_png

sys.path.append(str(Path(__file__).resolve().parents[1] / "generador_sinteticas"))
from generar_sinteticas import (  # noqa: E402
    CAMERA_PROFILES, render_gaussian_source, render_laser_cone, write_asicap_txt)

SALIDA = Path("data/porculeras_6248")

# Los campos "campo" (px/fotograma) no existen en la batería original: son desplazamientos
# del orden de los medidos en las series reales del 28/10.
BASE = dict(seeing=2.7, cielo=12.0, trazo=0.0, sat_snr=0.0, sat_vel=(0.0, 0.0), haz_snr=0.0,
            jitter=1.5, prob=1.0, apertura=0.24, saturar=False)
ESCENARIOS = {
    "01_rasa_tenue_campo_denso_laser": dict(
        n=12, semilla=101, estrellas=120, area=1024 * 1024, sat_snr=2.6, sat_vel=(2.5, -1.8),
        haz_snr=90, jitter=2.5, saturar=True, campo=(60.0, -22.0)),
    "02_rasa_seguimiento_estrellas_trazo": dict(
        n=15, semilla=102, estrellas=80, area=1024 * 1024, trazo=22.0, sat_snr=3.5, sat_vel=(0.4, -0.2),
        haz_snr=75, prob=0.7, saturar=True, campo=(-52.0, 36.0)),
    "03_rasa_satelite_rapido_mal_seeing": dict(
        n=15, semilla=103, estrellas=60, area=1024 * 1024, seeing=4.5, sat_snr=4.0, sat_vel=(14.0, -9.0),
        haz_snr=80, jitter=4.0, campo=(-2.0, -25.0)),
    "04_rasa_sin_satelite_control_fp": dict(
        n=10, semilla=104, estrellas=100, area=1024 * 1024, trazo=12.0, haz_snr=80, prob=0.8,
        saturar=True, campo=(27.0, 20.0)),
    "05_rasa_cielo_brillante_luna": dict(
        n=12, semilla=105, estrellas=50, area=1024 * 1024, cielo=110.0, sat_snr=2.8, sat_vel=(-3.2, 2.1),
        haz_snr=60, prob=0.8, campo=(68.0, -71.0)),
    "09_rasa_2k_ultra_denso_lento": dict(
        n=12, semilla=106, estrellas=200, area=2048 * 1536, seeing=3.8, sat_snr=3.3, sat_vel=(0.6, 0.3),
        haz_snr=85, apertura=0.35, saturar=True, campo=(5.5, -2.4)),
}


def generar(nombre: str, destino: Path) -> None:
    e = {**BASE, **ESCENARIOS[nombre]}
    perfil = CAMERA_PROFILES["RASA"]
    ancho, alto = perfil["native_width"], perfil["native_height"]
    lectura = perfil["read_noise"]
    sigma = e["seeing"] / perfil["scale_arcsec"] / 2.354820045
    ruido_fondo = math.sqrt(e["cielo"] + lectura ** 2)
    rng = np.random.default_rng(e["semilla"])
    destino.mkdir(parents=True, exist_ok=True)

    dx, dy = e["campo"]
    recorrido = np.array([dx, dy]) * (e["n"] - 1)
    # Estrellas en una zona mayor que el sensor, para que sigan entrando al desplazarse.
    minimo = np.minimum(0, -recorrido)
    maximo = np.array([ancho, alto]) + np.maximum(0, -recorrido)
    densidad = e["estrellas"] / e["area"]
    num = int(densidad * np.prod(maximo - minimo))
    estrellas = rng.uniform(minimo, maximo, size=(num, 2))
    amplitud = rng.uniform(8.0, 65.0, size=num) * lectura
    if e["saturar"]:
        amplitud[0] = perfil["max_adu"] * 1.4
        estrellas[0] = rng.uniform((500, 500), (2000, 1500))
    angulo = math.atan2(dy, dx)  # el trazo sigue la dirección del movimiento
    trazo = (e["trazo"] * math.cos(angulo), e["trazo"] * math.sin(angulo))

    centro = np.array(Config().centro_busqueda)
    sat0 = centro + rng.uniform(-60, 60, size=2)
    punta = sat0 + (10.0, 45.0)

    verdad = {"escenario": nombre, "width": ancho, "height": alto, "frames": []}
    for i in range(e["n"]):
        capa = np.zeros((alto, ancho), np.float32)
        for (x, y), a in zip(estrellas + (dx * i, dy * i), amplitud):
            render_gaussian_source(capa, x, y, a, sigma, *trazo)
        sat = None
        if e["sat_snr"] > 0:
            x, y = sat0 + np.array(e["sat_vel"]) * i
            render_gaussian_source(capa, x, y, e["sat_snr"] * ruido_fondo, sigma,
                                   e["sat_vel"][0] * 0.5, e["sat_vel"][1] * 0.5)
            sat = {"x": float(x), "y": float(y)}
        haz = bool(e["haz_snr"] > 0 and rng.random() <= e["prob"])
        if haz:
            tx, ty = punta + rng.normal(0.0, e["jitter"], size=2)
            render_laser_cone(capa, tx, ty, math.pi / 2, e["haz_snr"] * ruido_fondo,
                              max(1.8, alto * 0.0012, sigma * 0.8), e["apertura"])
        capa += e["cielo"]
        img = rng.poisson(capa).astype(np.float32)
        img += rng.normal(0.0, lectura, size=img.shape).astype(np.float32)
        img = np.clip(np.rint(img), 0, 255).astype(np.uint8)
        fichero = f"2026-10-28-1924_4-CapObj_{i:04d}.PNG"
        Image.fromarray(img).save(destino / fichero, compress_level=1)
        write_asicap_txt(destino / f"{fichero}.txt", perfil, ancho, alto)
        verdad["frames"].append({"file": fichero, "satellite": sat, "laser": haz})
        print(f"  {nombre}: {i + 1}/{e['n']}", end="\r", flush=True)
    (destino / "ground_truth.json").write_text(json.dumps(verdad, indent=1), encoding="utf-8")
    print()


def evaluar(serie: Path, tolerancia: float, detalle: bool) -> None:
    verdad = json.loads((serie / "ground_truth.json").read_text(encoding="utf-8"))["frames"]
    det = DetectorSatelite(Config())
    aciertos = falsos = esperados = haz_bien = haz_total = 0
    errores, tiempos = [], []
    for i, (ruta, v) in enumerate(zip(listar_png(serie), verdad)):
        r = det.procesar(leer_png(ruta), ruta.name)
        sat = v["satellite"]
        error = math.dist((r.x, r.y), (sat["x"], sat["y"])) if r.x is not None and sat else None
        if detalle:
            print(f"    f{i:02d} {r.estado:11s} error={'-' if error is None else f'{error:.2f}'} "
                  f"haz={r.haz_visto} (verdad {v['laser']})")
        # La primera confirmación posible es el fotograma 4 (3 para la mediana + 3 detecciones).
        if i < 4:
            continue
        tiempos.append(sum(r.tiempos_ms.values()))
        confirmado = r.estado == "siguiendo" and r.medida_nueva
        bien = confirmado and error is not None and error <= tolerancia
        esperados += sat is not None
        aciertos += bien
        falsos += confirmado and not bien
        if bien:
            errores.append(error)
        haz_total += 1
        haz_bien += r.haz_visto == (sum(f["laser"] for f in verdad[max(0, i - 4):i + 1]) >= 3)
    err = f"{np.median(errores):.2f}" if errores else "-"
    print(f"{serie.name:38s} aciertos {aciertos:2d}/{esperados:<2d}  falsos {falsos:2d}/{haz_total:<2d}  "
          f"error mediano {err:>5s} px  haz {haz_bien}/{haz_total}  {np.median(tiempos):.0f} ms")


def main() -> None:
    ap = argparse.ArgumentParser(description="Batería porculera RASA a 6248x4176.")
    ap.add_argument("orden", choices=["generar", "evaluar"])
    ap.add_argument("--solo", help="prefijo del escenario, p. ej. 02")
    ap.add_argument("--dir", type=Path, default=SALIDA)
    ap.add_argument("--tolerancia", type=float, default=3.0, help="error máximo de un acierto, en px")
    ap.add_argument("--detalle", action="store_true", help="una línea por fotograma")
    args = ap.parse_args()
    nombres = [n for n in ESCENARIOS if not args.solo or n.startswith(args.solo)]
    for nombre in nombres:
        if args.orden == "generar":
            generar(nombre, args.dir / nombre)
        else:
            evaluar(args.dir / nombre, args.tolerancia, args.detalle)


if __name__ == "__main__":
    main()
