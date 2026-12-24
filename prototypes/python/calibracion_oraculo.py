"""PRUEBA (prototipo en Python, no es código del producto) – issue 29.

Oráculo de valores esperados para los tests de `libs/calibration`.
Contrato: docs/diseno/calibracion.md (§2.2, §2.3, §4.4, §6.1, §8.3, §9, §14).

Qué hace:
  1. Implementa en Python las fórmulas del contrato:
       - px -> (dAz·cos El, dEl)            §2.2
       - su inversa (arcsec -> px)           §4.4
       - reducción de resolución por k       §6.1
       - dAz con umbral cerca del cénit      §8.3
       - cota de incertidumbre               §9.1
  2. Calcula los valores esperados de los tests 1, 2, 3, 6, 8, 11 y 15 de §14,
     partiendo de los parámetros de config/calibration.json (el JSON de §10.1).
  3. Imprime cada caso con su entrada y su salida, y lo compara con la cifra
     escrita en calibracion.md (con la tolerancia de §14). Si alguna no
     coincide, lo dice y el script termina con código 1.

Uso (desde la raíz del repositorio):
    python -X utf8 -I prototypes/python/calibracion_oraculo.py

No usa imágenes, ni dpot, ni SuperNOVAS; solo la biblioteca estándar.
Las cifras «del documento» están copiadas a mano de calibracion.md: si el
documento cambia, hay que actualizarlas aquí.
"""
import json
import math
import sys
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[2]
RUTA_JSON = RAIZ / "config" / "calibration.json"

fallos = []


# ---------------------------------------------------------------- fórmulas

def px_a_cielo(dx, dy, escala, roll_deg, mirrored=False):
    """§2.2: (dx, dy) en px (objeto - referencia, y hacia abajo) -> (dAz·cos El, dEl) en arcsec."""
    r = math.radians(roll_deg)
    ux = (-dx if mirrored else dx) * escala
    uy = -dy * escala
    return (ux * math.cos(r) + uy * math.sin(r),
            -ux * math.sin(r) + uy * math.cos(r))


def cielo_a_px(daz_cos_el, d_el, escala, roll_deg, mirrored=False):
    """§4.4: inversa de §2.2, de arcsec del cielo a (dx, dy) en px."""
    r = math.radians(roll_deg)
    ux = daz_cos_el * math.cos(r) - d_el * math.sin(r)
    uy = daz_cos_el * math.sin(r) + d_el * math.cos(r)
    return ((-ux if mirrored else ux) / escala, -uy / escala)


def reducir(p, k):
    """§6.1: píxel de resolución completa -> píxel reducido por k."""
    return (p + 0.5) / k - 0.5


def daz(daz_cos_el, el_deg, umbral_deg=85.0):
    """§8.3: dAz = dAz·cos El / cos El; ausente (None) con El por encima del umbral."""
    if el_deg > umbral_deg:
        return None
    return daz_cos_el / math.cos(math.radians(el_deg))


def cota(d_arcsec, escala, sigma_escala, sigma_roll_deg):
    """§9.1: (por giro, por escala, total) en arcsec, para un desvío |d|."""
    por_giro = d_arcsec * math.radians(sigma_roll_deg)
    por_escala = d_arcsec * sigma_escala / escala
    return por_giro, por_escala, math.hypot(por_giro, por_escala)


# ---------------------------------------------------------------- utilidades

def compara(etiqueta, obtenido, esperado, tol, relativa=False):
    """Imprime el caso y registra un fallo si no coincide con la cifra del documento."""
    if esperado is None:
        print(f"    {etiqueta}: obtenido {obtenido:.6f}  (el documento no da cifra)")
        return
    dif = abs(obtenido - esperado)
    limite = tol * abs(esperado) if relativa else tol
    ok = dif <= limite
    unidad = f"tol {tol:g}" + (" relativa" if relativa else "")
    print(f"    {etiqueta}: obtenido {obtenido:.6f} | esperado {esperado} | "
          f"dif {dif:.6f} ({unidad}) -> {'OK' if ok else 'NO COINCIDE'}")
    if not ok:
        fallos.append(f"{etiqueta}: {obtenido:.6f} frente a {esperado}")


def centro_sensor(w, h):
    return ((w - 1) / 2, (h - 1) / 2)


# ---------------------------------------------------------------- datos

with open(RUTA_JSON, encoding="utf-8") as f:
    cal = json.load(f)["cameras"]

SFEL = cal["ASI585MC"]
RASA = cal["ASI2600MM"]
ESC_SFEL = SFEL["arcsec_per_px"]["value"]
ROLL_SFEL = SFEL["roll_deg"]["value"]
ESC_RASA = RASA["arcsec_per_px"]["value"]      # 1,9325 (D13)
ROLL_RASA = RASA["roll_deg"]["value"]
ESC_RASA_DPOT = 1.932                          # rasaCamera() de dpot (oráculo, §2.3)
C_SFEL = centro_sensor(SFEL["sensor"]["width_px"], SFEL["sensor"]["height_px"])
C_RASA = centro_sensor(RASA["sensor"]["width_px"], RASA["sensor"]["height_px"])

print("Parámetros leídos de config/calibration.json")
print(f"  SFEL (ASI585MC): escala {ESC_SFEL} ''/px, giro {ROLL_SFEL} deg, centro del sensor {C_SFEL}")
print(f"  RASA (ASI2600MM): escala {ESC_RASA} ''/px (dpot: {ESC_RASA_DPOT}), giro {ROLL_RASA} deg, "
      f"centro del sensor {C_RASA}")
assert (ESC_SFEL, ROLL_SFEL, C_SFEL) == (0.0758, 1.0, (1919.5, 1079.5))
assert (ROLL_RASA, C_RASA) == (-0.76, (3123.5, 2087.5))

# Filas de la tabla de §2.3: (nombre, cámara, centroide, referencia, cifras del documento).
# Cifras con la escala de dpot (1,932 en RASA); las de SFEL no cambian.
FILAS = [
    ("SFEL, 100 px a la derecha del centro", "sfel", (C_SFEL[0] + 100, C_SFEL[1]), C_SFEL, (7.579, -0.132)),
    ("SFEL, 100 px hacia arriba (dy = -100)", "sfel", (C_SFEL[0], C_SFEL[1] - 100), C_SFEL, (0.132, 7.579)),
    ("SFEL, centroide (2000,0; 1000,0) respecto al centro", "sfel", (2000.0, 1000.0), C_SFEL, (6.206, 5.919)),
    ("SFEL, el mismo centroide respecto al diafragma (1964,5; 1159,7)", "sfel", (2000.0, 1000.0),
     (1964.5, 1159.7), (2.902, 12.057)),
    ("SFEL, Matar (1689,6; 1607,6) respecto al centro", "sfel", (1689.6, 1607.6), C_SFEL, (-18.122, -39.720)),
    ("RASA, 100 px a la derecha del centro", "rasa", (C_RASA[0] + 100, C_RASA[1]), C_RASA, (193.183, 2.563)),
    ("RASA, 100 px hacia arriba (dy = -100)", "rasa", (C_RASA[0], C_RASA[1] - 100), C_RASA, (-2.563, 193.183)),
    ("RASA, centroide (3500,0; 2000,0) respecto al centro", "rasa", (3500.0, 2000.0), C_RASA, (725.092, 178.683)),
]
# Únicas cifras que el documento da con la escala 1,9325 (§2.3, tercer párrafo).
CIFRAS_RASA_19325 = {
    "RASA, centroide (3500,0; 2000,0) respecto al centro": (725.280, 178.729),
    "RASA, 100 px a la derecha del centro": (193.233, 2.564),
}


def par(camara, escala_rasa):
    if camara == "sfel":
        return ESC_SFEL, ROLL_SFEL
    return escala_rasa, ROLL_RASA


# ---------------------------------------------------------------- tests 1 y 2

print("\n=== Tests 1 y 2 (§14): filas de la tabla de §2.3, tolerancia 1e-3'' ===")
for nombre, cam, cen, ref, doc in FILAS:
    dx, dy = cen[0] - ref[0], cen[1] - ref[1]
    print(f"  {nombre}")
    print(f"    entrada: centroide {cen}, referencia {ref} -> dx = {dx:.4f}, dy = {dy:.4f} px")
    esc, roll = par(cam, ESC_RASA_DPOT)
    a, e = px_a_cielo(dx, dy, esc, roll)
    etiqueta_esc = f"escala {esc}"
    compara(f"dAz·cos El ({etiqueta_esc})", a, doc[0], 1e-3)
    compara(f"dEl        ({etiqueta_esc})", e, doc[1], 1e-3)
    if cam == "rasa":
        a2, e2 = px_a_cielo(dx, dy, ESC_RASA, roll)
        doc2 = CIFRAS_RASA_19325.get(nombre, (None, None))
        compara(f"dAz·cos El (escala {ESC_RASA})", a2, doc2[0], 1e-3)
        compara(f"dEl        (escala {ESC_RASA})", e2, doc2[1], 1e-3)
        cociente = ESC_RASA / ESC_RASA_DPOT
        print(f"    cociente de escalas {cociente:.6f} (el documento: 1,000259, +0,0259 %); "
              f"cociente de vectores: {a2 / a:.6f}, {e2 / e:.6f}")
        compara("cociente dAz·cos El", a2 / a, 1.000259, 1e-6)
        compara("cociente dEl", e2 / e, 1.000259, 1e-6)

print("\n  Conversión a dAz (§2.3, tabla de elevaciones; filas en negrita, escala de dpot)")
sfel_neg = px_a_cielo(80.5, -79.5, ESC_SFEL, ROLL_SFEL)[0]
rasa_neg = px_a_cielo(376.5, -87.5, ESC_RASA_DPOT, ROLL_RASA)[0]
DOC_DAZ = {45.0: (8.777, 1025.43), 85.0: (71.208, 8319.49), 89.5: (711.180, 83090.44)}
for el, (doc_s, doc_r) in DOC_DAZ.items():
    print(f"    El = {el}° (cos El = {math.cos(math.radians(el)):.5f}); "
          f"entrada dAz·cos El: SFEL {sfel_neg:.4f}, RASA {rasa_neg:.4f}")
    # §8.3 con umbral 85° por defecto: 89,5° queda por encima; aquí se aplica sin umbral,
    # que es lo que muestra la tabla de §2.3 (el umbral se prueba en el test 8).
    compara(f"SFEL dAz a {el}°", daz(sfel_neg, el, 90.0), doc_s, 1e-4, relativa=True)
    compara(f"RASA dAz a {el}°", daz(rasa_neg, el, 90.0), doc_r, 1e-4, relativa=True)

# ---------------------------------------------------------------- test 3

print("\n=== Test 3 (§14): Matar respecto a sensor_center, frente al ROA (-18''; -40''), tol 0,5'' ===")
mx, my = 1689.6, 1607.6
a, e = px_a_cielo(mx - C_SFEL[0], my - C_SFEL[1], ESC_SFEL, ROLL_SFEL)
print(f"  entrada: centroide ({mx}; {my}), referencia sensor_center {C_SFEL}, SFEL")
compara("dAz·cos El frente al ROA", a, -18.0, 0.5)
compara("dEl frente al ROA", e, -40.0, 0.5)
compara("dAz·cos El frente a §2.3", a, -18.122, 1e-3)
compara("dEl frente a §2.3", e, -39.720, 1e-3)

# ---------------------------------------------------------------- test 6

print("\n=== Test 6 (§14): reducción k = 1, 2, 3 y 4; ejemplo de §6.2, invariante < 1e-9'' ===")
REF_FS = (1964.5, 1159.7)
CEN = (2000.0, 1000.0)
a0, e0 = px_a_cielo(CEN[0] - REF_FS[0], CEN[1] - REF_FS[1], ESC_SFEL, ROLL_SFEL)
print(f"  entrada: referencia field_stop {REF_FS}, centroide {CEN}, SFEL; completa: "
      f"{a0:.6f}; {e0:.6f}")
compara("completa dAz·cos El", a0, 2.902, 1e-3)
compara("completa dEl", e0, 12.057, 1e-3)
DOC_K2 = {"ref": (982.0, 579.6), "cen": (999.75, 499.75), "d": (17.75, -79.85)}
for k in (1, 2, 3, 4):
    ref_k = (reducir(REF_FS[0], k), reducir(REF_FS[1], k))
    cen_k = (reducir(CEN[0], k), reducir(CEN[1], k))
    dx, dy = cen_k[0] - ref_k[0], cen_k[1] - ref_k[1]
    a, e = px_a_cielo(dx, dy, ESC_SFEL * k, ROLL_SFEL)
    print(f"  k = {k}: escala_k {ESC_SFEL * k:.4f}; referencia ({ref_k[0]:.4f}; {ref_k[1]:.4f}), "
          f"centroide ({cen_k[0]:.4f}; {cen_k[1]:.4f}), (dx, dy) = ({dx:.4f}; {dy:.4f})")
    compara("  dAz·cos El frente a la completa", a, a0, 1e-9)
    compara("  dEl frente a la completa", e, e0, 1e-9)
    if k == 2:
        compara("  k=2 referencia x", ref_k[0], DOC_K2["ref"][0], 5e-3)
        compara("  k=2 referencia y", ref_k[1], DOC_K2["ref"][1], 5e-3)
        compara("  k=2 centroide x", cen_k[0], DOC_K2["cen"][0], 5e-3)
        compara("  k=2 centroide y", cen_k[1], DOC_K2["cen"][1], 5e-3)
        compara("  k=2 dx", dx, DOC_K2["d"][0], 5e-3)
        compara("  k=2 dy", dy, DOC_K2["d"][1], 5e-3)
    # El centro del sensor se conserva: ((W-1)/2 + 0,5)/k - 0,5 = (W/k - 1)/2
    w, h = SFEL["sensor"]["width_px"], SFEL["sensor"]["height_px"]
    compara("  centro del sensor conservado (x)", reducir(C_SFEL[0], k), (w / k - 1) / 2, 1e-9)
    compara("  centro del sensor conservado (y)", reducir(C_SFEL[1], k), (h / k - 1) / 2, 1e-9)
# k = 2 coincide con rawToGrey(v) = (v - 0,5)/2 de dpot
for v in (0.0, 1919.5, 3839.0):
    compara(f"  k=2 frente a rawToGrey({v})", reducir(v, 2), (v - 0.5) / 2, 1e-12)

# ---------------------------------------------------------------- test 8

print("\n=== Test 8 (§14, parte del umbral): dAz con umbral 85° (§8.3) ===")
print(f"  entrada: dAz·cos El = {sfel_neg:.4f}'' (SFEL, fila en negrita)")
for el in (45.0, 85.0, 85.0001, 89.5):
    r = daz(sfel_neg, el)
    print(f"    El = {el}° -> {'dAz = %.4f' % r if r is not None else 'ausente (NearZenith)'}")
esperado_presente = {45.0: True, 85.0: True, 85.0001: False, 89.5: False}
for el, pres in esperado_presente.items():
    ok = (daz(sfel_neg, el) is not None) == pres
    if not ok:
        fallos.append(f"umbral con El = {el}")
    print(f"    El = {el}°: {'presente' if pres else 'ausente'} esperado -> {'OK' if ok else 'NO COINCIDE'}")

# ---------------------------------------------------------------- test 11

print("\n=== Test 11 (§14): cota de incertidumbre, tabla de §9.2, tolerancia 1 % ===")
sig_s_sfel = SFEL["arcsec_per_px"]["sigma"]
sig_r_sfel = SFEL["roll_deg"]["sigma"]
sig_s_rasa = RASA["arcsec_per_px"]["sigma"]
sig_r_rasa = RASA["roll_deg"]["sigma"]
sk = {"sfel": (SFEL["arcsec_per_px"]["sigma_kind"], SFEL["roll_deg"]["sigma_kind"]),
      "rasa": (RASA["arcsec_per_px"]["sigma_kind"], RASA["roll_deg"]["sigma_kind"])}
for cam, tipos in sk.items():
    estadistica = all(t == "dispersion_1sigma" for t in tipos)
    esperado = (cam == "rasa")
    print(f"  {cam.upper()}: sigma_kind {tipos} -> statistical = {estadistica}, complete = True "
          f"(esperado statistical = {esperado}) -> {'OK' if estadistica == esperado else 'NO COINCIDE'}")
    if estadistica != esperado:
        fallos.append(f"statistical de {cam}")

# (nombre, cámara, centroide, referencia, |d|, por giro, por escala, total) del documento
# (el centroide de la esquina es el píxel (0,0)); |d| por filas de la tabla de §9.2.
FILAS_COTA = [
    ("SFEL, centroide (2000,0; 1000,0)", "sfel", (2000.0, 1000.0), (8.576, 0.030, 0.034, 0.045)),
    ("SFEL, esquina del campo", "sfel", (0.0, 0.0), (166.929, 0.583, 0.661, 0.881)),
    ("RASA, centroide (3500,0; 2000,0)", "rasa", (3500.0, 2000.0), (746.977, 1.173, 0.116, 1.179)),
    ("RASA, 100 px del centro", "rasa", (C_RASA[0] + 100, C_RASA[1]), (193.250, 0.304, 0.030, 0.305)),
    ("RASA, esquina del campo", "rasa", (0.0, 0.0), (7260.109, 11.404, 1.127, 11.460)),
]
for nombre, cam, cen, doc in FILAS_COTA:
    if cam == "sfel":
        esc, roll, ss, sr, ref = ESC_SFEL, ROLL_SFEL, sig_s_sfel, sig_r_sfel, C_SFEL
    else:
        esc, roll, ss, sr, ref = ESC_RASA, ROLL_RASA, sig_s_rasa, sig_r_rasa, C_RASA
    dx, dy = cen[0] - ref[0], cen[1] - ref[1]
    a, e = px_a_cielo(dx, dy, esc, roll)
    d = math.hypot(a, e)
    g, s, t = cota(d, esc, ss, sr)
    print(f"  {nombre}: entrada (dx, dy) = ({dx:.1f}; {dy:.1f}) px, escala {esc}, sigma_s {ss}, "
          f"sigma_r {sr} deg; relativo {100 * t / d:.3f} %")
    compara("|d|", d, doc[0], 0.01, relativa=True)
    compara("por giro", g, doc[1], 0.01, relativa=True)
    compara("por escala", s, doc[2], 0.01, relativa=True)
    compara("total", t, doc[3], 0.01, relativa=True)
compara("relativo SFEL (%)", 100 * math.hypot(sig_s_sfel / ESC_SFEL, math.radians(sig_r_sfel)), 0.53, 0.01,
        relativa=True)
compara("relativo RASA (%)", 100 * math.hypot(sig_s_rasa / ESC_RASA, math.radians(sig_r_rasa)), 0.158, 0.01,
        relativa=True)
print("  Con sigma = null en alguna σ, la cota es inferior: complete = false (no calculable aquí sin σ).")

# ---------------------------------------------------------------- test 15

print("\n=== Test 15 (§14): centro del C-SPAD (§4.4), tolerancia 0,01 px ===")
off = (5.0, -3.0)
print(f"  entrada: SFEL, escala {ESC_SFEL}, giro {ROLL_SFEL}, offset ({off[0]:+}''; {off[1]:+}''), "
      f"receiver_axis {C_SFEL}")
dx, dy = cielo_a_px(off[0], off[1], ESC_SFEL, ROLL_SFEL)
centro = (C_SFEL[0] + dx, C_SFEL[1] + dy)
compara("dx", dx, 66.64, 0.01)
compara("dy", dy, 38.42, 0.01)
compara("centro x", centro[0], 1986.14, 0.01)
compara("centro y", centro[1], 1117.92, 0.01)
print("  con offset (0, 0): el centro del C-SPAD es el centro del sensor")
dx0, dy0 = cielo_a_px(0.0, 0.0, ESC_SFEL, ROLL_SFEL)
compara("offset 0: dx", dx0, 0.0, 1e-12)
compara("offset 0: dy", dy0, 0.0, 1e-12)
ra, re = px_a_cielo(dx, dy, ESC_SFEL, ROLL_SFEL)
print("  ida y vuelta del ejemplo con la fórmula de §2.2 (el documento: (+5,000; -3,000))")
compara("dAz·cos El", ra, 5.0, 1e-9)
compara("dEl", re, -3.0, 1e-9)

print("  ida y vuelta, giro positivo, negativo y cero, mirrored verdadero y falso (error < 1e-9'')")
peor = 0.0
for roll in (ROLL_SFEL, -0.76, 0.0, 37.5, -90.0):
    for esp in (False, True):
        for (oa, oe) in ((5.0, -3.0), (-12.5, 8.0), (0.0, 0.0)):
            ddx, ddy = cielo_a_px(oa, oe, ESC_SFEL, roll, esp)
            ba, be = px_a_cielo(ddx, ddy, ESC_SFEL, roll, esp)
            err = max(abs(ba - oa), abs(be - oe))
            peor = max(peor, err)
            print(f"    giro {roll:+7.2f}, mirrored {str(esp):5}, offset ({oa:+6.1f}; {oe:+5.1f}) "
                  f"-> px ({ddx:+9.4f}; {ddy:+9.4f}) -> ({ba:+.6f}; {be:+.6f})  error {err:.2e}")
print(f"  peor error de ida y vuelta: {peor:.2e}'' -> {'OK' if peor < 1e-9 else 'NO COINCIDE'}")
if peor >= 1e-9:
    fallos.append("ida y vuelta del test 15")

# ---------------------------------------------------------------- resumen

print()
if fallos:
    print(f"RESULTADO: {len(fallos)} cifra(s) NO coinciden con calibracion.md:")
    for f in fallos:
        print(f"  - {f}")
    sys.exit(1)
print("RESULTADO: todas las cifras coinciden con las escritas en calibracion.md.")
