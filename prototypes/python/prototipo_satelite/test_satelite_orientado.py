"""
PRUEBA (prototipo en Python) - Issue #27. Pruebas de satelite_orientado.py.

Usa las secuencias en memoria de test_satelite_estatico.py. El haz sintético empieza en
(808, 630) y baja hasta el borde.

  python prototypes/python/prototipo_satelite/test_satelite_orientado.py
"""

from __future__ import annotations

import math
import unittest

import numpy as np

import satelite_estatico as sat
from satelite_orientado import DetectorOrientado
from test_satelite_estatico import CALIENTE, config, secuencia, sumar_fuente

PUNTA = (808.0, 630.0)
DENTRO = (808.4, 760.3)
LEJOS = (600.3, 560.6)


def con_movimiento(inicio, velocidad, n=12, flujo=600.0, **kw):
    """(imagen, posición verdadera): el satélite avanza 'velocidad' px por fotograma."""
    for i, img in enumerate(secuencia(n=n, satelite=None, **kw)):
        pos = (inicio[0] + i * velocidad[0], inicio[1] + i * velocidad[1])
        capa = img.astype(np.float64)
        sumar_fuente(capa, *pos, flujo)
        yield np.clip(np.rint(capa), 0, 255).astype(np.uint8), pos


def procesar(clase=DetectorOrientado, cfg=None, **kw):
    det = clase(cfg or config(), [CALIENTE])
    return [det.procesar(img) for img in secuencia(**kw)]


class PruebasSateliteOrientado(unittest.TestCase):
    def assertSigue(self, res, verdad, tolerancia=0.7, desde=4):
        for r in res[desde:]:
            self.assertEqual(r.estado, "siguiendo")
            self.assertLess(math.dist((r.x, r.y), verdad), tolerancia, f"fotograma {r.fotograma}")

    def test_sin_haz_igual_que_la_base(self):
        base = procesar(sat.DetectorSatelite, haz=False)
        orientado = procesar(haz=False)
        for a, b in zip(base, orientado):
            self.assertEqual((a.estado, a.x, a.y, a.saturado), (b.estado, b.x, b.y, b.saturado))

    def test_satelite_en_la_punta_del_haz(self):
        self.assertSigue(procesar(satelite=PUNTA, flujo_sat=600.0), PUNTA, 1.5)

    def test_satelite_dentro_del_haz(self):
        self.assertSigue(procesar(satelite=DENTRO, flujo_sat=900.0), DENTRO, 1.0)

    def test_satelite_lejos_del_haz(self):
        # Al arrancar, con 3 fotogramas en la mediana, aún compite una estrella cercana (también en la base)
        self.assertSigue(procesar(satelite=LEJOS), LEJOS, desde=6)

    def test_sin_satelite_no_confirma_nada(self):
        for semilla in (2, 3, 4):
            res = procesar(satelite=None, semilla=semilla)
            self.assertNotIn("siguiendo", [r.estado for r in res], f"semilla {semilla}")

    def test_centroide_en_movimiento_no_va_retrasado(self):
        velocidad = (0.5, -0.3)
        det = DetectorOrientado(config(), [CALIENTE])
        errores = [math.dist((r.x, r.y), pos)
                   for img, pos in con_movimiento((600.0, 580.0), velocidad)
                   for r in [det.procesar(img)] if r.medida_nueva and r.estado == "siguiendo"]
        self.assertGreaterEqual(len(errores), 6)
        # Medido sobre la mediana de 5 fotogramas iría 2 por detrás (1,17 px)
        self.assertLess(float(np.median(errores)), 0.4)

    def test_saturado(self):
        res = procesar(flujo_sat=200_000, sigma_sat=8.0, satelite=LEJOS)
        self.assertTrue(res[-1].saturado)
        self.assertLess(math.dist((res[-1].x, res[-1].y), LEJOS), 0.5)

    def test_saturacion_segun_el_formato(self):
        self.assertEqual(sat.umbral_saturacion(np.zeros(1, np.uint8)), 255)
        self.assertEqual(sat.umbral_saturacion(np.zeros(1, np.float32)), 255)  # FIT, ya dividido por 256
        self.assertEqual(sat.umbral_saturacion(np.zeros(1, np.uint16)), 65280)
        self.assertEqual(sat.umbral_saturacion(np.zeros(1, np.uint16), 4095), 4095)

    def test_desvio_con_la_calibracion(self):
        cfg = sat.Config()
        escala, giro, espejo = sat.calibracion("ASI2600MM")
        self.assertEqual((cfg.escala_arcsec_px, cfg.giro_deg, cfg.espejo), (escala, giro, espejo))
        d_az, d_el = sat.desvio_mount(200, 100, 201, 201, cfg)  # 100 px a la derecha del centro
        self.assertAlmostEqual(d_az, 100 * escala * math.cos(math.radians(giro)))
        self.assertAlmostEqual(d_el, -100 * escala * math.sin(math.radians(giro)))
        d_az, d_el = sat.desvio_mount(100, 0, 201, 201, cfg)  # 100 px hacia arriba
        self.assertAlmostEqual(d_az, 100 * escala * math.sin(math.radians(giro)))
        self.assertAlmostEqual(d_el, 100 * escala * math.cos(math.radians(giro)))


if __name__ == "__main__":
    unittest.main()
