"""
PRUEBA (prototipo en Python) - Issue #27. Pruebas de satelite_estatico.py.

Genera en memoria secuencias sintéticas que se comportan como las reales del 28/10:
satélite quieto, estrellas en trazo que saltan decenas de píxeles por fotograma,
haz láser que entra por abajo y un píxel caliente.

  python prototypes/python/prototipo_satelite/test_satelite_estatico.py           # pruebas
  python prototypes/python/prototipo_satelite/test_satelite_estatico.py errores   # error de centroide
"""

from __future__ import annotations

import math
import sys
import unittest

import numpy as np

from satelite_estatico import Config, DetectorSatelite, desvio_mount

ANCHO, ALTO = 1600, 1200
CENTRO = (800.0, 600.0)
CALIENTE = (860, 560)
SIGMA_PSF = 1.4 / 2.3548  # FWHM de 1,4 px (RASA)


def config() -> Config:
    return Config(centro_busqueda=CENTRO, semilado_roi=400)


def sumar_fuente(img, x, y, flujo, sigma=SIGMA_PSF):
    """Gaussiana integrada en cada píxel (con submuestreo 5x5)."""
    r = int(math.ceil(5 * sigma)) + 1
    xa, xb = max(0, int(x) - r), min(img.shape[1], int(x) + r + 1)
    ya, yb = max(0, int(y) - r), min(img.shape[0], int(y) + r + 1)
    if xa >= xb or ya >= yb:
        return
    sub = (np.arange(5) + 0.5) / 5 - 0.5
    xs = (np.arange(xa, xb)[:, None] + sub).ravel()
    ys = (np.arange(ya, yb)[:, None] + sub).ravel()
    gx = np.exp(-((xs - x) ** 2) / (2 * sigma ** 2)).reshape(xb - xa, 5).mean(1)
    gy = np.exp(-((ys - y) ** 2) / (2 * sigma ** 2)).reshape(yb - ya, 5).mean(1)
    img[ya:yb, xa:xb] += flujo / (2 * math.pi * sigma ** 2) * gy[:, None] * gx[None, :]


def secuencia(n=10, satelite=(812.3, 587.6), flujo_sat=250.0, sigma_sat=SIGMA_PSF,
              campo=(60.0, -22.0), haz=True, maniobra_en=None, semilla=1):
    rng = np.random.default_rng(semilla)
    estrellas = rng.uniform((-600, -400), (ANCHO + 600, ALTO + 400), size=(350, 2))
    flujos = rng.uniform(300, 3000, size=len(estrellas))
    desplazado = np.zeros(2)
    for i in range(n):
        img = rng.normal(20.0, 4.0, size=(ALTO, ANCHO))
        paso = np.array(campo)
        if maniobra_en is not None and i == maniobra_en:
            paso = paso + (90.0, 70.0)
        if i:
            desplazado += paso
        for (x, y), f in zip(estrellas + desplazado, flujos):
            for t in np.linspace(0, 0.6, 30):  # trazo: exposición de parte del intervalo
                sumar_fuente(img, x + t * campo[0], y + t * campo[1], f / 30)
        if haz:
            yy = np.arange(int(CENTRO[1]) + 30, ALTO)
            xx = np.arange(ANCHO)
            ancho_haz = 6 + 0.03 * (yy - yy[0])
            perfil = np.exp(-((xx[None, :] - (CENTRO[0] + 8)) ** 2) / (2 * ancho_haz[:, None] ** 2))
            img[yy] += 150 * perfil
        if satelite is not None:
            sumar_fuente(img, *satelite, flujo_sat, sigma_sat)
        img[CALIENTE[1], CALIENTE[0]] = 150
        yield np.clip(np.rint(img), 0, 255).astype(np.uint8)


def procesar(**kw):
    det = DetectorSatelite(config(), [CALIENTE])
    return [det.procesar(img) for img in secuencia(**kw)]


class PruebasSateliteEstatico(unittest.TestCase):
    def test_satelite_tenue_con_estrellas_en_trazo_y_haz(self):
        res = procesar()
        for r in res[4:]:
            self.assertEqual(r.estado, "siguiendo")
            self.assertLess(math.dist((r.x, r.y), (812.3, 587.6)), 0.5)
            self.assertTrue(r.haz_visto)
            self.assertFalse(r.saturado)
        self.assertLess(math.dist(res[-1].desplazamiento_campo, (60, -22)), 3)

    def test_sin_satelite_no_confirma_nada(self):
        for semilla in (2, 3, 4):
            res = procesar(satelite=None, semilla=semilla)
            self.assertNotIn("siguiendo", [r.estado for r in res], f"semilla {semilla}")

    def test_sin_haz(self):
        self.assertFalse(any(r.haz_visto for r in procesar(haz=False)))

    def test_objetivo_grande_y_saturado(self):
        res = procesar(flujo_sat=200_000, sigma_sat=8.0, haz=False)
        self.assertEqual(res[-1].estado, "siguiendo")
        self.assertTrue(res[-1].saturado)
        self.assertLess(math.dist((res[-1].x, res[-1].y), (812.3, 587.6)), 0.5)

    def test_maniobra_marca_inestable_y_conserva_el_valor(self):
        res = procesar(n=14, maniobra_en=8)
        self.assertEqual(res[8].estado, "inestable")
        self.assertFalse(res[8].medida_nueva)
        self.assertTrue(all(r.x is not None for r in res[8:]))  # nunca se pierde el valor
        self.assertEqual(res[-1].estado, "siguiendo")

    def test_campo_quieto_avisa(self):
        res = procesar(campo=(0.0, 0.0), haz=False)
        self.assertTrue(any(a.startswith("campo_quieto") for a in res[-1].avisos))

    def test_signos_del_desvio(self):
        cfg = Config(giro_deg=0.0)
        d_az, d_el = desvio_mount(110, 90, 201, 201, cfg)  # a la derecha y arriba del centro
        self.assertAlmostEqual(d_az, 10 * cfg.escala_arcsec_px)
        self.assertAlmostEqual(d_el, 10 * cfg.escala_arcsec_px)


def errores_centroide(ensayos=30):
    """Error frente a la verdad sintética, por técnica y flujo (criterio 1 del issue)."""
    rng = np.random.default_rng(7)
    print("flujo  detectados  mediana/p95 del error en px: cog | ventana | gauss")
    for flujo in (150, 250, 500, 1500):
        err = {"cog": [], "ventana": [], "gauss": []}
        for i in range(ensayos):
            verdad = tuple(np.array((812.0, 588.0)) + rng.uniform(-0.5, 0.5, 2))
            det = DetectorSatelite(config(), [CALIENTE])
            for img in secuencia(n=5, satelite=verdad, flujo_sat=flujo, haz=False, semilla=100 + i):
                r = det.procesar(img)
            if r.medida_nueva and math.dist((r.x, r.y), verdad) < 3:
                for k, v in r.centroides.items():
                    err[k].append(math.dist(v, verdad))
        celdas = " | ".join(
            f"{np.median(v):.3f}/{np.percentile(v, 95):.3f}" if v else "-" for v in err.values())
        print(f"{flujo:5d}  {len(err['cog']):4d}/{ensayos}    {celdas}")


if __name__ == "__main__":
    if sys.argv[1:] == ["errores"]:
        errores_centroide()
    else:
        unittest.main()
