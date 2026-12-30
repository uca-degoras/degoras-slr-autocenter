"""
PRUEBA - RASA: intento de detectar fuera, cerca y dentro del haz sin falsos positivos.
No modifica satelite_estatico.py; reutiliza sus funciones.

  1. Confirmación independiente: un candidato solo vale si aparece en DOS medianas sin
     fotogramas en común (los 5 anteriores y los 5 últimos).
  2. Zonas: fuera del haz, la detección de siempre; dentro, el hessiano (responde a puntos,
     no a líneas), con su propio umbral k_haz.
  3. k_haz se ajusta con series SIN satélite.

No incluye la detección de maniobras del detector original: si el telescopio maniobra, esta
prueba no se entera.

Uso: python prototypes/python/prototipo_satelite/pruebas/rasa_combinado.py <serie> [--k-haz 7] [--calientes prototypes/python/prototipo_satelite/pruebas/calientes_rasa.json]
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from collections import deque
from dataclasses import replace
from pathlib import Path

import numpy as np
from scipy import ndimage

AQUI = Path(__file__).resolve().parent
sys.path.insert(0, str(AQUI))
import deteccion_convoluciones as conv  # noqa: E402
from satelite_orientado import mascara_haz  # noqa: E402

sat = conv.sat
VENTANA = 5


def candidatos(img: np.ndarray, cfg, x0: int, y0: int, k_haz: float) -> list:
    normales = sat.detectar(img, cfg, x0, y0)
    sat.clasificar(normales, cfg)
    haz = mascara_haz(img)

    def dentro(c) -> bool:
        return bool(haz[int(round(c.y - y0)), int(round(c.x - x0))])

    salida = [c for c in normales if c.clase == "compacto" and not dentro(c)]
    if haz.any():
        puntos = sat.detectar(conv.filtrar(img, "hessiano"), replace(cfg, k=k_haz), x0, y0)
        sat.clasificar(puntos, cfg)
        salida += [c for c in puntos if c.clase == "compacto" and dentro(c)]
    return salida


class DetectorCombinado:
    def __init__(self, k_haz: float = 7.0, cfg=None, calientes=None):
        self.cfg = cfg or sat.Config()
        self.k_haz = k_haz
        self.calientes = calientes or []
        self.rois: deque = deque(maxlen=VENTANA)
        self.historia: deque = deque(maxlen=VENTANA + 1)  # candidatos de cada fotograma
        self.posicion = None
        self.aciertos = 0

    def procesar(self, img: np.ndarray):
        """Devuelve (confirmado, (x, y) o None)."""
        cfg = self.cfg
        roi, x0, y0 = sat.recortar_roi(img, cfg)
        self.rois.append(sat.corregir_calientes(roi, x0, y0, self.calientes))
        if len(self.rois) < VENTANA:
            return False, None
        quieta = sat.mediana_temporal(list(self.rois))
        self.historia.append(candidatos(quieta, cfg, x0, y0, self.k_haz))
        if len(self.historia) <= VENTANA:  # aún no hay una mediana sin fotogramas comunes
            return False, None

        antes = self.historia[0]
        validos = [c for c in self.historia[-1]
                   if any(math.dist((c.x, c.y), (a.x, a.y)) <= cfg.puerta_px for a in antes)]
        ref, limite = (self.posicion, cfg.puerta_px) if self.posicion else (cfg.centro_busqueda, cfg.radio_busqueda)
        validos = [c for c in validos if math.dist((c.x, c.y), ref) <= limite]
        if not validos:
            self.posicion, self.aciertos = None, 0
            return False, None
        e = min(validos, key=lambda c: math.dist((c.x, c.y), ref))
        self.posicion, self.aciertos = (e.x, e.y), self.aciertos + 1

        fondo, _ = sat.fondo_y_ruido(quieta, cfg.tam_celda)
        x, y = sat.centroide_ventana(quieta - fondo, e.x - x0, e.y - y0)
        return self.aciertos >= cfg.m_confirmar, (x + x0, y + y0)


def main() -> None:
    ap = argparse.ArgumentParser(description="Detección RASA por zonas y confirmación independiente (prueba).")
    ap.add_argument("serie", type=Path)
    ap.add_argument("--k-haz", type=float, default=7.0)
    ap.add_argument("--calientes", type=Path)
    args = ap.parse_args()
    calientes = []
    if args.calientes:
        calientes = [tuple(p) for p in json.loads(args.calientes.read_text(encoding="utf-8"))]
    det = DetectorCombinado(args.k_haz, calientes=calientes)
    for i, (_, img) in enumerate(sat.leer_fotogramas(sat.elegir_serie(args.serie))):
        confirmado, p = det.procesar(img)
        pos = "-" if p is None else f"({p[0]:8.2f},{p[1]:8.2f})"
        print(f"f{i:03d} {'siguiendo' if confirmado else 'sin confirmar':13s} {pos}")


if __name__ == "__main__":
    main()
