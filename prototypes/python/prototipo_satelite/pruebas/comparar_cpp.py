"""
Compara el detector de satélite de C++ (issue #44) con el prototipo, sobre las mismas series (registro del 26/12/2026).

  python -X utf8 prototypes/python/prototipo_satelite/pruebas/comparar_cpp.py <carpeta_salida> \\
         --banco <BM_DeteccionSatelite.exe> --dll <carpetas con las DLL> \\
         [--pruebas E9 FIJA E14 E11 COSTE] [--gate-misses 5 10] [--procesos 4]
  python -X utf8 .../comparar_cpp.py <carpeta_salida> --subconjunto <carpeta_series> [--banco ...]

  E9    RASA, 255 series de barrido_haz.py --modo final (semillas 31 32 33)
  FIJA  585MC, 270 series de bateria_sinteticas.py --camaras 585MC
  E14   585MC, 270 series de la misma batería con --haz-variable
  E11   centroide_y_coste.py, satélite quieto, sin haz y sin saturar: 12 series de cada cámara
  COSTE las series de coste de E11, de una en una y sin nada más en marcha

Cada serie se genera, la procesan Python y C++ y se borra. Los resultados se guardan por fotograma: si se corta, al
relanzar continúa. Los de Python (python.jsonl) se conservan aunque cambie el ejecutable; los de C++ van en un fichero
por ejecutable. Sin --banco solo se hace la parte de Python.

Con --subconjunto se usan 40 series fijas que quedan guardadas (imágenes y resultado de Python) en esa carpeta, para
repetir la parte de C++ en pocos minutos.
"""

from __future__ import annotations

import argparse
import functools
import hashlib
import json
import math
import os
import shutil
import subprocess
import sys
import time
from collections import Counter, defaultdict
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import barrido_haz as bh  # noqa: E402
import bateria_sinteticas as bat  # noqa: E402
import centroide_y_coste as cyc  # noqa: E402
import huella  # noqa: E402

menu = bat.menu
CALIBRACION = menu.REPO / "config" / "calibration.json"
# Ficheros de los que dependen las series y los resultados de Python (no este: se puede retocar el informe).
FICHEROS = ("satelite_estatico.py", "satelite_orientado.py", "satelite_585.py", "generar_sinteticas_new.py",
            "menu_satelites.py", "bateria_sinteticas.py", "barrido_haz.py", "centroide_y_coste.py")

# Por prueba: cámara, fotogramas por serie, primero que se puntúa, tolerancia de acierto (px) y cifra publicada.
PRUEBAS = {
    "E9": {"camara": "RASA", "n": bh.N, "desde": bh.DESDE, "tol": 3.0, "publicado": 72.7, "titulo": "RASA (E9)"},
    "FIJA": {"camara": "585MC", "n": bat.FOTOGRAMAS, "desde": bat.DESDE, "tol": bat.PLAN["585MC"]["tol"],
             "publicado": 90.9, "titulo": "585MC, haz fijo"},
    "E14": {"camara": "585MC", "n": bat.FOTOGRAMAS, "desde": bat.DESDE, "tol": bat.PLAN["585MC"]["tol"],
            "publicado": 89.6, "titulo": "585MC, haz variable (E14)"},
    "E11": {"n": cyc.FOTOGRAMAS, "desde": cyc.DESDE, "titulo": "Satélite quieto (E11)"},
    "COSTE": {"n": cyc.FOTOGRAMAS, "desde": cyc.DESDE, "titulo": "Coste (E11)"},
}
# Tabla de aceptación del plan de la #44, fijada antes de medir.
MAX_PUNTOS, MAX_FALSAS, MIN_ACUERDO, COSTE_MS = 2.0, 0.5, 98.0, 100.0
MAX_ERROR = {"RASA": 0.15, "585MC": 0.50}
MISMA_POSICION = {"RASA": 0.5, "585MC": 2.0}  # px: diferencia máxima para contar como la misma decisión


# ------------------------------------------------------------------ series

def camara_de(s: tuple) -> str:
    return PRUEBAS[s[0]].get("camara") or s[1]


def series_de(prueba: str) -> list[tuple]:
    """(prueba, argumentos del generador de esa prueba...)."""
    if prueba == "E9":  # el mismo recorrido que barrido_haz.main
        return [("E9", h, q, l, s) for s in (31, 32, 33) for h in bh.HAZ for q in bh.SNRS
                for l in (bh.LASER if h != "sin" else bh.LASER[:1])]
    if prueba in ("FIJA", "E14"):
        sufijo = bat.VARIABLE if prueba == "E14" else ""
        plan = bat.PLAN["585MC"]
        return [(prueba, t + sufijo, h, q, s) for t in plan["tipos"] for h in bat.POSICIONES for q in plan["snr"]
                for s in bat.SEMILLAS]
    if prueba == "E11":
        return [("E11", c, "sin", q, s) for c, p in cyc.PLAN.items() for q in p["snr"][:-1] for s in cyc.SEMILLAS]
    return [("COSTE", c, h, p["snr"][2], 1) for c, p in cyc.PLAN.items() for h in ("sin", "cerca")]


def series_subconjunto() -> list[tuple]:
    """40 series (unos 8,5 GB) con todas las posiciones del haz, SNR y potencias del láser."""
    salida = [("E9", "sin", 0, bh.LASER[0], 31), ("E9", "sin", 8, bh.LASER[0], 32)]
    for i, h in enumerate(h for h in bh.HAZ if h != "sin"):
        salida += [("E9", h, bh.SNRS[(i + j) % len(bh.SNRS)], l, 31 + j % 3) for j, l in enumerate(bh.LASER)]
    plan = bat.PLAN["585MC"]
    tipos = list(plan["tipos"])
    for i, h in enumerate(bat.POSICIONES):
        for j in range(4):
            variable = (i + j) % 2 == 1
            salida.append(("E14" if variable else "FIJA", tipos[(i + j) % 3] + (bat.VARIABLE if variable else ""), h,
                           plan["snr"][(i + 2 * j + j // 3) % len(plan["snr"])], bat.SEMILLAS[j % 3]))
    return salida + [("E11", "RASA", "sin", 10, 1), ("E11", "585MC", "sin", 2, 1)]


def clave(s: tuple) -> str:
    return "|".join(f"{v:g}" if isinstance(v, (int, float)) else v for v in s)


def generar(s: tuple, carpeta: Path) -> None:
    """La serie, con el código de la prueba original."""
    if s[0] == "E9":
        bh.generar(*s[1:], carpeta)
    elif s[0] in ("FIJA", "E14"):
        orden = bat.orden_generador("585MC", *s[1:])
        subprocess.run([sys.executable, str(menu.GENERADOR), *orden, "--out-dir", str(carpeta)], check=True,
                       capture_output=True)
    else:
        cyc.generar(*s[1:], carpeta)


# ------------------------------------------------------------------ detectores

def pasar_python(s: tuple, carpeta: Path) -> list[dict]:
    """Una fila por fotograma con las mismas claves que escribe el banco de C++."""
    camara = camara_de(s)
    det = cyc.detector(camara, "orientado" if camara == "RASA" else "colores")
    filas = []
    for _, img in menu.fotogramas_de(carpeta):
        t = time.perf_counter()
        r = det.procesar(img)
        ms = (time.perf_counter() - t) * 1000
        c = r.medida_nueva
        filas.append({"candidata": c, "confirmado": r.estado == "siguiendo", "x": r.x if c else None,
                      "y": r.y if c else None, "saturado": bool(r.saturado) if c else False, "ms": round(ms, 1),
                      "maniobra": r.estado == "inestable"})
    return filas


def pasar_cpp(s: tuple, carpeta: Path, banco: str, dll: list[str], gate: int, pipeline: bool = True) -> list[dict]:
    orden = [banco, str(carpeta), "--camara", camara_de(s), "--calibracion", str(CALIBRACION)]
    orden += ["--gate-misses", str(gate)] if camara_de(s) == "RASA" else []
    orden += ["--pipeline"] if pipeline else []
    entorno = {**os.environ, "PATH": os.pathsep.join([*dll, os.environ["PATH"]])}
    r = subprocess.run(orden, capture_output=True, text=True, encoding="utf-8", env=entorno)
    if r.returncode:
        raise RuntimeError(f"el banco ha salido con {r.returncode}: {r.stderr.strip()[-300:]}")
    filas = [json.loads(linea) for linea in r.stdout.splitlines()]
    if len(filas) != PRUEBAS[s[0]]["n"]:
        raise RuntimeError(f"el banco ha dado {len(filas)} fotogramas de {PRUEBAS[s[0]]['n']}")
    return filas


def una(s: tuple, raiz: str, conservar: bool, con_python: bool, gates: list[int], banco: str | None,
        dll: list[str]) -> tuple[tuple, dict]:
    """Genera la serie si no está, pasa lo que falte y la borra."""
    carpeta = Path(raiz) / clave(s).replace("|", "_").replace(" ", "-").replace(",", "")
    guardado = carpeta / "python.json"
    try:
        if not (carpeta / "ground_truth.json").exists():  # es lo último que escribe el generador
            shutil.rmtree(carpeta, ignore_errors=True)
            generar(s, carpeta)
        verdad = json.loads((carpeta / "ground_truth.json").read_text(encoding="utf-8"))["frames"]
        sal = {"verdad": [None if not f["satellite"] else [f["satellite"]["x"], f["satellite"]["y"]] for f in verdad]}
        if con_python:
            marca = huella.huella({"serie": clave(s)}, FICHEROS)
            previo = json.loads(guardado.read_text(encoding="utf-8")) if guardado.exists() else {}
            sal["python"] = previo["filas"] if previo.get("huella") == marca else pasar_python(s, carpeta)
            if conservar:
                guardado.write_text(json.dumps({"huella": marca, "filas": sal["python"]}), encoding="utf-8")
        for g in gates:
            sal[f"cpp{g}"] = pasar_cpp(s, carpeta, banco, dll, g)
        return s, sal
    finally:
        if not conservar:
            shutil.rmtree(carpeta, ignore_errors=True)


# ------------------------------------------------------------------ resultados guardados

class Guardado:
    """Un .jsonl con {clave, ...} por línea, junto a su huella."""

    def __init__(self, ruta: Path, **opciones):
        huella.comprobar(ruta.with_suffix(".huella"), ruta.exists(), FICHEROS, **opciones)
        self.ruta = ruta
        self.datos = {}
        if ruta.exists():
            for linea in ruta.read_text(encoding="utf-8").splitlines():
                try:
                    d = json.loads(linea)
                except json.JSONDecodeError:  # línea a medias de una ejecución cortada
                    continue
                self.datos[d.pop("clave")] = d

    def guardar(self, k: str, d: dict) -> None:
        self.datos[k] = d
        nueva = self.ruta.exists() and self.ruta.stat().st_size and not self.ruta.read_bytes().endswith(b"\n")
        with self.ruta.open("a", encoding="utf-8") as f:
            f.write(("\n" if nueva else "") + json.dumps({"clave": k, **d}) + "\n")


# ------------------------------------------------------------------ cuentas

def punto(f: dict):
    return None if f["x"] is None else (f["x"], f["y"])


def puntuar(series: list[tuple], filas: dict, verdad: dict, acierto) -> dict:
    """Detección y falsas alarmas con la clasificación de la batería. 'acierto(f)' -> (confirmado, posición)."""
    n, errores = Counter(), []
    for s in series:
        p = PRUEBAS[s[0]]
        tol = p.get("tol") or cyc.PLAN[camara_de(s)]["tol"]
        for i in range(p["desde"], p["n"]):
            v = verdad[clave(s)][i]
            confirmado, pos = acierto(filas[clave(s)][i])
            grupo, error = bat.clasificar(confirmado, pos, v and {"x": v[0], "y": v[1]}, tol)
            n[grupo] += 1
            n["con"] += v is not None
            if grupo == "VP":
                errores.append(error)
    total = n["VP"] + n["VN"] + n["FP"] + n["FN"]
    return {"det": 100 * n["VP"] / n["con"] if n["con"] else math.nan, "fp": n["FP"], "total": total,
            "falsas": 100 * n["FP"] / total if total else math.nan,
            "error": float(np.median(errores)) if errores else math.nan, "medidos": len(errores)}


def detector(f: dict):
    return f["confirmado"] and f["candidata"], punto(f)


def pipeline(f: dict):
    """Lo que sirve el pipeline: vector recién medido, que solo lo hay en Tracking."""
    return f["fresco"], None if f["vector"] is None else tuple(f["vector"])


def acuerdo(series, py: dict, cpp: dict) -> dict:
    """Misma decisión por fotograma: los dos sin candidata, o con ella a MISMA_POSICION px o menos."""
    iguales = total = saturado = con_alguna = iguales_alguna = 0
    distancias, malas = [], Counter()
    for s in series:
        k = clave(s)
        for a, b in zip(py[k], cpp[k], strict=True):
            total += 1
            igual = a["candidata"] == b["candidata"]
            if a["candidata"] and b["candidata"]:
                d = math.dist(punto(a), punto(b))
                distancias.append(d)
                saturado += a["saturado"] != b["saturado"]
                igual = d <= MISMA_POSICION[camara_de(s)]
            iguales += igual
            if a["candidata"] or b["candidata"]:
                con_alguna += 1
                iguales_alguna += igual
            malas[k] += not igual
    return {"pct": 100 * iguales / total if total else math.nan, "total": total, "con_las_dos": len(distancias),
            "con_alguna": con_alguna, "pct_alguna": 100 * iguales_alguna / con_alguna if con_alguna else math.nan,
            "p99": float(np.percentile(distancias, 99)) if distancias else math.nan,
            "max": max(distancias, default=math.nan), "saturado": saturado,
            "malas": [(k, v) for k, v in malas.most_common(15) if v]}


def resumen_pipeline(series, filas: dict, verdad: dict) -> list:
    r = puntuar(series, filas, verdad, pipeline)
    estados, inestables, perdidas, maniobras, cambios = Counter(), Counter(), 0, 0, 0
    for s in series:
        previo = "Searching"
        for f in filas[clave(s)]:
            estados[f["estado"]] += 1
            maniobras += f["maniobra"]
            cambios += f["cambio_global"]
            if f["estado"] != previo:
                perdidas += f["estado"] == "Lost"
                if f["estado"] == "Unstable":
                    inestables["+".join(f["causas"])] += 1
            previo = f["estado"]
    texto = ", ".join(f"{k} {v}" for k, v in estados.most_common())
    causas = ", ".join(f"{k} {v}" for k, v in inestables.items())
    return [f"{r['det']:.1f} %", f"{r['falsas']:.2f} % ({r['fp']})", texto, cambios, maniobras,
            f"{sum(inestables.values())}" + (f" ({causas})" if causas else ""),
            perdidas]


def tabla(cabecera: list[str], filas: list[list]) -> str:
    return "\n".join("| " + " | ".join(map(str, f)) + " |" for f in [cabecera, ["---"] * len(cabecera), *filas]) + "\n"


def veredicto(ok: bool) -> str:
    return "sí" if ok else "**NO**"


def veredicto_series(ok: bool, hechas: int, pedidas: int) -> str:
    """Una serie que falla no entra en las cuentas: sin todas las series no se da por cumplido."""
    return veredicto(ok) if hechas == pedidas else f"**NO** (faltan {pedidas - hechas} series)"


def informe(pruebas: list[str], py: dict, cpp: dict[int, dict], verdad: dict, pedidas: dict, entero: bool,
            coste: list, banco: str) -> str:
    """cpp: {gate_misses: {clave: filas}}. 'entero' = baterías completas: se compara con las cifras publicadas."""
    base = cpp.get(5, {})
    hechas = {p: [s for s in pedidas[p] if clave(s) in py and clave(s) in base] for p in pruebas}
    out = [f"# Detector de satélite: C++ frente al prototipo\n\n- Ejecutable: `{banco}`\n- Series comparadas: "
           + ", ".join(f"{p} {len(hechas[p])} de {len(pedidas[p])}" for p in pruebas) + "\n"]
    if not entero:
        out.append("- **Subconjunto fijo de series:** sus cifras no se comparan con las publicadas, sino con las del "
                   "prototipo sobre las mismas series.\n")
    filas = []
    for p in ("E9", "FIJA", "E14"):
        if not pedidas.get(p):
            continue
        n = len(hechas[p]), len(pedidas[p])
        if not n[0]:
            filas.append([PRUEBAS[p]["titulo"], "-", "-", "-", "-", veredicto_series(False, *n)])
            continue
        a, b = (puntuar(hechas[p], d, verdad, detector) for d in (py, base))
        completa = entero and n[0] == n[1]
        referencia = PRUEBAS[p]["publicado"] if completa else a["det"]
        texto = f"{referencia:.1f} %" + ("" if completa else " (Python, mismas series)")
        filas.append([PRUEBAS[p]["titulo"] + ": detección", texto, f"{a['det']:.1f} %", f"{b['det']:.1f} %",
                      f"a ≤ {MAX_PUNTOS:g} puntos", veredicto_series(abs(b["det"] - referencia) <= MAX_PUNTOS, *n)])
        filas.append([PRUEBAS[p]["titulo"] + ": falsas alarmas", "0,0 %", f"{a['falsas']:.2f} % ({a['fp']})",
                      f"{b['falsas']:.2f} % ({b['fp']} de {b['total']})", f"≤ {MAX_FALSAS:g} %",
                      veredicto_series(b["falsas"] <= MAX_FALSAS, *n)])
    for camara, publicado in (("RASA", "0,12"), ("585MC", "0,41")):
        g = [s for s in hechas.get("E11", []) if s[1] == camara]
        n = len(g), sum(s[1] == camara for s in pedidas.get("E11", []))
        if n[1] and not n[0]:
            filas.append([f"{camara}: error mediano, quieto y sin haz", "-", "-", "-", "-", veredicto_series(False, *n)])
        if g:
            a, b = (puntuar(g, d, verdad, detector) for d in (py, base))
            filas.append([f"{camara}: error mediano, quieto y sin haz", f"{publicado} px" if entero else "-",
                          f"{a['error']:.3f} px ({a['medidos']})", f"{b['error']:.3f} px ({b['medidos']})",
                          f"≤ {MAX_ERROR[camara]:.2f} px", veredicto_series(b["error"] <= MAX_ERROR[camara], *n)])
    acuerdos = {}
    for camara in MISMA_POSICION:
        g = [s for p in pruebas for s in hechas[p] if camara_de(s) == camara]
        if g:
            r = acuerdos[camara] = acuerdo(g, py, base)
            filas.append([f"{camara}: misma decisión por fotograma", "-", "-", f"{r['pct']:.2f} % de {r['total']}",
                          f"≥ {MIN_ACUERDO:g} %", veredicto_series(
                              r["pct"] >= MIN_ACUERDO, len(g),
                              sum(camara_de(s) == camara for p in pruebas for s in pedidas[p]))])
    filas += coste
    out.append("\n## Tabla de aceptación\n\n" + tabla(
        ["Medida (detector, regla del prototipo)", "Referencia", "Python", "C++", "Se acepta", "Cumple"], filas))

    if acuerdos:
        out.append("\n## Acuerdo con Python\n\nMisma decisión: los dos sin candidata, o los dos con ella a la "
                   "distancia indicada o menos. Cuentan todos los fotogramas. Como en muchos ninguno da "
                   "candidata, se da también el acuerdo solo donde la da al menos uno.\n\n" + tabla(
                       ["Cámara", "Distancia", "Acuerdo", "Acuerdo con candidata", "Con candidata en los dos", "Percentil 99", "Máximo",
                        "Saturación distinta"],
                       [[c, f"{MISMA_POSICION[c]:g} px", f"{r['pct']:.2f} %",
                         f"{r['pct_alguna']:.2f} % de {r['con_alguna']}", r["con_las_dos"], f"{r['p99']:.3f} px",
                         f"{r['max']:.3f} px", r["saturado"]] for c, r in acuerdos.items()]))
        malas = [[f"`{k.replace('|', ' / ')}`", v] for r in acuerdos.values() for k, v in r["malas"]]
        if malas:
            out.append("\nSeries con más fotogramas distintos:\n\n" + tabla(["Serie", "Fotogramas distintos"], malas))

    filas = []
    for p in ("E9", "FIJA", "E14"):
        posicion = 1 if p == "E9" else 2
        grupos = defaultdict(list)
        for s in hechas.get(p, []):
            grupos[s[posicion]].append(s)
        for haz, g in grupos.items():
            a, b = (puntuar(g, d, verdad, detector) for d in (py, base))
            filas.append([PRUEBAS[p]["titulo"], haz, len(g), f"{a['det']:.1f} / {a['falsas']:.2f}",
                          f"{b['det']:.1f} / {b['falsas']:.2f}"])
    if filas:
        out.append("\n## Por posición del haz\n\nDetección / falsas alarmas, en %.\n\n"
                   + tabla(["Prueba", "Haz", "Series", "Python", "C++"], filas))

    filas = []
    for g, datos in sorted(cpp.items()):
        for p in ("E9", "FIJA", "E14"):
            s = [s for s in pedidas.get(p, []) if clave(s) in datos and clave(s) in verdad]
            if s:
                filas.append([PRUEBAS[p]["titulo"], g if PRUEBAS[p]["camara"] == "RASA" else "-", len(s),
                              *resumen_pipeline(s, datos, verdad)])
    if filas:
        out.append("\n## Pipeline completo (M = 5, N = 10)\n\nDetección: fotogramas con vector `Fresh` a la "
                   "tolerancia de la prueba. Ninguna serie tiene maniobras: todo `global_change` y toda entrada en "
                   "`Unstable` son falsos.\n\n" + tabla(
                       ["Prueba", "gate_misses", "Series", "Detección", "Falsas alarmas", "Fotogramas por estado",
                        "`global_change`", "Maniobras del detector", "Entradas en Unstable",
                        "Entradas en Lost"], filas))
    return "".join(out)


def medir_coste(raiz: Path, banco: str, dll: list[str], conservar: bool) -> list[list]:
    """Mediana de ms por fotograma, sin lectura, con el detector solo y una serie detrás de otra."""
    filas = []
    for s in series_de("COSTE"):
        carpeta = raiz / clave(s).replace("|", "_")
        if not (carpeta / "ground_truth.json").exists():
            shutil.rmtree(carpeta, ignore_errors=True)
            generar(s, carpeta)
        desde = PRUEBAS["COSTE"]["desde"]
        ms = [float(np.median([f["ms"] for f in filas_[desde:]])) for filas_ in
              (pasar_python(s, carpeta), pasar_cpp(s, carpeta, banco, dll, 5, pipeline=False))]
        if not conservar:
            shutil.rmtree(carpeta)
        publicado = {"RASA": (470, 562), "585MC": (952, 966)}[s[1]][s[2] == "cerca"]
        filas.append([f"{s[1]}: coste por fotograma, {'con' if s[2] == 'cerca' else 'sin'} haz", f"{publicado} ms",
                      f"{ms[0]:.0f} ms", f"{ms[1]:.0f} ms", f"objetivo {COSTE_MS:g} ms", veredicto(ms[1] <= COSTE_MS)])
        print(filas[-1], flush=True)
    return filas


# ------------------------------------------------------------------ programa

def main() -> None:
    ap = argparse.ArgumentParser(description="Detector de satélite de C++ frente al prototipo de Python.")
    ap.add_argument("salida", type=Path, help="carpeta de resultados y del informe")
    ap.add_argument("--banco", type=Path, help="ejecutable BM_DeteccionSatelite; sin él, solo Python")
    ap.add_argument("--dll", nargs="*", default=[], help="carpetas que se añaden al PATH del ejecutable")
    ap.add_argument("--pruebas", nargs="+", choices=list(PRUEBAS), default=list(PRUEBAS))
    ap.add_argument("--gate-misses", type=int, nargs="+", default=[5],
                    help="RASA: valores que se pasan; el 5 es el del prototipo y se pasa siempre")
    ap.add_argument("--subconjunto", type=Path, help="usar las 40 series fijas y guardarlas en esta carpeta")
    ap.add_argument("--temporal", type=Path, help="dónde generar las series (por defecto, en la salida)")
    ap.add_argument("--procesos", type=int, default=4)
    args = ap.parse_args()
    args.salida.mkdir(parents=True, exist_ok=True)
    banco = str(args.banco.resolve()) if args.banco else None
    raiz = args.subconjunto or args.temporal or args.salida / "temporal"
    raiz.mkdir(parents=True, exist_ok=True)

    python = Guardado(args.salida / "python.jsonl")
    sello = hashlib.sha256(args.banco.read_bytes()).hexdigest()[:12] if banco else ""
    gates = sorted({5, *args.gate_misses}) if banco else []
    cpp = {g: Guardado(args.salida / f"cpp_{sello}_gate{g}.jsonl") for g in gates}

    pruebas = [p for p in args.pruebas if p != "COSTE"]
    todas = series_subconjunto() if args.subconjunto else [s for p in pruebas for s in series_de(p)]
    pedidas = {p: [s for s in todas if s[0] == p] for p in pruebas}

    def faltan(s):  # en la 585MC no hay gate_misses: solo se pasa una vez
        return [g for g in gates if clave(s) not in cpp[g].datos and (g == 5 or camara_de(s) == "RASA")]

    tareas = [(s, clave(s) not in python.datos, faltan(s)) for p in pruebas for s in pedidas[p]]
    tareas = [t for t in tareas if t[1] or t[2]]
    print(f"{len(tareas)} series por hacer de {sum(map(len, pedidas.values()))}", flush=True)
    fallos = []
    tarea = functools.partial(una, raiz=str(raiz), conservar=args.subconjunto is not None, banco=banco,
                              dll=args.dll)
    with ProcessPoolExecutor(args.procesos) as ex:
        futuros = {ex.submit(tarea, s, con_python=p, gates=g): s for s, p, g in tareas}
        for n, f in enumerate(as_completed(futuros), 1):
            try:
                s, r = f.result()
            except Exception as e:  # una serie rota no para la batería, pero sale en el informe
                fallos.append(f"{clave(futuros[f])}: {type(e).__name__}: {e}")
                print("FALLO", fallos[-1], flush=True)
                continue
            if "python" in r:
                python.guardar(clave(s), {"verdad": r["verdad"], "filas": r["python"]})
            for g in gates:
                if f"cpp{g}" in r:
                    cpp[g].guardar(clave(s), {"filas": r[f"cpp{g}"]})
            if n % 10 == 0 or n == len(tareas):
                print(f"{time.strftime('%H:%M:%S')} {n}/{len(tareas)}", flush=True)

    if banco:
        coste = medir_coste(raiz, banco, args.dll, args.subconjunto is not None) if "COSTE" in args.pruebas else []
        texto = informe(pruebas, {k: d["filas"] for k, d in python.datos.items()},
                        {g: {k: d["filas"] for k, d in c.datos.items()} for g, c in cpp.items()},
                        {k: d["verdad"] for k, d in python.datos.items()}, pedidas, args.subconjunto is None, coste,
                        f"{args.banco.name} ({sello})")
        if fallos:
            texto += "\n## Series que han fallado\n\n" + "".join(f"- {f}\n" for f in fallos)
        destino = args.salida / f"informe_{sello}.md"
        destino.write_text(texto, encoding="utf-8")
        print(texto)
        print(f"Informe: {destino}")
    sys.exit(1 if fallos else 0)


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    main()
