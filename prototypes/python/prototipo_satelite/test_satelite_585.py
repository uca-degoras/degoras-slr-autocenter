"""
PRUEBA (prototipo en Python) - Issue #27. Pruebas de satelite_585.py.

Genera en memoria mosaicos RGGB de 1920x1080: satélite blanco, haz verde que sube desde el
borde inferior hasta (980, 620) y ruido.

  python prototypes/python/prototipo_satelite/test_satelite_585.py
"""

from __future__ import annotations

import math
import unittest

import numpy as np

import satelite_estatico as sat
from satelite_585 import Config585, Detector585

ANCHO, ALTO = 1920, 1080
PUNTA = (980.0, 620.0)
BLANCO, LASER = (1.10, 1.0, 1.00), (0.10, 1.0, 0.20)  # (R, G, B) relativos al verde
DENTRO = (980.0, 800.0)
LEJOS = (760.0, 480.0)


def secuencia(n=8, satelite=LEJOS, velocidad=(0.0, 0.0), brillo=80.0, sigma=16.0, haz=True, semilla=1):
    """(mosaico, posición verdadera)."""
    rng = np.random.default_rng(semilla)
    yy, xx = np.mgrid[:ALTO, :ANCHO].astype(np.float32)
    haz_luz = np.zeros((ALTO, ANCHO), np.float32)
    if haz:
        d = yy - PUNTA[1]
        ancho = 40 + 0.15 * np.clip(d, 0, None)
        haz_luz = np.where(d >= 0, 60 * np.exp(-((xx - PUNTA[0]) ** 2) / (2 * ancho ** 2)), 0).astype(np.float32)
    for i in range(n):
        pos = None
        estrella = 0.0
        if satelite is not None:
            pos = (satelite[0] + i * velocidad[0], satelite[1] + i * velocidad[1])
            estrella = brillo * np.exp(-((xx - pos[0]) ** 2 + (yy - pos[1]) ** 2) / (2 * sigma ** 2))
        planos = [20 + estrella * BLANCO[c] + haz_luz * LASER[c] for c in range(3)]
        raw = np.empty((ALTO, ANCHO), np.float32)
        raw[0::2, 0::2] = planos[0][0::2, 0::2]
        raw[0::2, 1::2] = planos[1][0::2, 1::2]
        raw[1::2, 0::2] = planos[1][1::2, 0::2]
        raw[1::2, 1::2] = planos[2][1::2, 1::2]
        raw += rng.normal(0.0, 3.0, raw.shape).astype(np.float32)
        yield np.clip(np.rint(raw), 0, 255).astype(np.uint8), pos


def procesar(cfg=None, **kw):
    det = Detector585(cfg)
    return [(det.procesar(img), pos) for img, pos in secuencia(**kw)]


class PruebasSatelite585(unittest.TestCase):
    def assertSigue(self, res, tolerancia=8.0):
        for r, pos in res[5:]:
            self.assertEqual(r.estado, "siguiendo")
            self.assertLess(math.dist((r.x, r.y), pos), tolerancia, f"fotograma {r.fotograma}")

    def test_sin_haz(self):
        res = procesar(haz=False)
        self.assertFalse(any(r.haz_visto for r, _ in res))
        self.assertSigue(res)

    def test_satelite_en_la_punta_del_haz(self):
        res = procesar(satelite=PUNTA)
        self.assertTrue(res[-1][0].haz_visto)
        self.assertSigue(res, 16.0)

    def test_satelite_dentro_del_haz(self):
        res = procesar(satelite=DENTRO)
        self.assertTrue(res[-1][0].en_haz)
        self.assertSigue(res, 16.0)

    def test_satelite_lejos_del_haz(self):
        self.assertSigue(procesar(satelite=LEJOS))

    def test_sin_satelite_no_confirma_nada(self):
        for haz in (False, True):
            res = procesar(satelite=None, haz=haz, semilla=5)
            self.assertNotIn("siguiendo", [r.estado for r, _ in res], f"haz={haz}")

    def test_centroide_en_movimiento_no_va_retrasado(self):
        res = procesar(n=10, velocidad=(8.0, -4.0), haz=False)
        errores = [math.dist((r.x, r.y), pos) for r, pos in res[5:] if r.medida_nueva]
        self.assertGreaterEqual(len(errores), 4)
        # Medido sobre la mediana de 3 fotogramas iría 1 por detrás (8,9 px)
        self.assertLess(float(np.median(errores)), 3.0)

    def test_saturado(self):
        self.assertTrue(procesar(brillo=600.0)[-1][0].saturado)
        self.assertFalse(procesar()[-1][0].saturado)

    def test_desvio_con_la_calibracion(self):
        cfg = Config585()
        escala, giro, _ = sat.calibracion("ASI585MC")
        self.assertEqual((cfg.escala_arcsec_px, cfg.giro_deg), (escala, giro))
        self.assertGreater(giro, 0)
        d_az, d_el = sat.desvio_mount(200, 100, 201, 201, cfg)  # 100 px a la derecha del centro
        self.assertAlmostEqual(d_az, 100 * escala * math.cos(math.radians(giro)))
        self.assertLess(d_el, 0)  # con giro positivo, la derecha del sensor baja en El


if __name__ == "__main__":
    unittest.main()
