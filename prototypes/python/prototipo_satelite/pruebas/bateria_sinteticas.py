"""
Batería sintética: genera series con generar_sinteticas_new.py, pasa todos los algoritmos,
clasifica cada fotograma en VP / VN / FP / FN contra ground_truth.json y escribe un Excel.

  python prototypes/python/prototipo_satelite/pruebas/bateria_sinteticas.py <carpeta_salida> [--procesos 8]

Las imágenes se generan en una carpeta temporal y se borran al terminar cada serie. Los
resultados se guardan serie a serie en resultados.jsonl: si se corta, al relanzar continúa.
"""

from __future__ import annotations

import argparse
import json
import math
import shutil
import subprocess
import sys
import tempfile
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import huella  # noqa: E402
import menu_satelites as menu  # noqa: E402

FOTOGRAMAS = menu.FOTOGRAMAS
DESDE = menu.DESDE
SEMILLAS = (102, 1, 2)
POSICIONES = ("sin", "lejos", "cerca", "dentro", "punta")
PLAN = {
    "RASA": {
        "algoritmos": menu.ALG_RASA, "tol": menu.CAMARAS["RASA"]["tol"], "snr": (0, 4, 6, 8, 10, 15, 20),
        "tipos": {"normal": [], "cielo brillante": ["--sky-bg", "45"], "campo denso": ["--num-stars", "5000"]},
    },
    "585MC": {
        "algoritmos": menu.ALG_585, "tol": menu.CAMARAS["585MC"]["tol"], "snr": (0, 0.5, 1, 2, 4, 8),
        "tipos": {"normal": [], "cielo brillante": ["--sky-bg", "90"], "mal seeing": ["--seeing", "4.0"]},
    },
}


# Con --haz-variable (solo 585MC): los mismos tipos de imagen, con el color del haz sorteado en cada serie.
# El rango es un supuesto: en las fotos reales no se ha podido medir con fiabilidad.
FUGA_HAZ = (0.05, 0.35)
VARIABLE = ", haz variable"
ALG_VARIABLE = ["colores_fijo", *menu.ALG_585]  # antes y después de estimar el color, sobre las mismas imágenes


def algoritmos(camara: str, tipo: str) -> list[str]:
    return ALG_VARIABLE if tipo.endswith(VARIABLE) else PLAN[camara]["algoritmos"]


def orden_generador(camara: str, tipo: str, haz: str, snr: float, semilla: int) -> list[str]:
    base = menu.argumentos_generador(camara, snr, haz, FOTOGRAMAS, semilla)
    extra = PLAN[camara]["tipos"][tipo.removesuffix(VARIABLE)]
    if tipo.endswith(VARIABLE):
        extra = extra + ["--laser-leak-range", *map(str, FUGA_HAZ)]
    return base + extra  # argparse se queda con el último valor repetido


def clasificar(confirmado: bool, p, verdad, tol: float):
    """(grupo, error en px). Un fotograma cae en un solo grupo."""
    error = math.dist(p, (verdad["x"], verdad["y"])) if confirmado and verdad else None
    if confirmado:
        return ("VP" if error is not None and error <= tol else "FP"), error
    return ("FN" if verdad else "VN"), None


def una_serie(tarea, buscar_estrellas=None):
    camara, tipo, haz, snr, semilla, temporal = tarea
    clave = f"{camara}|{tipo}|{haz}|{snr:g}|{semilla}"
    carpeta = Path(temporal) / clave.replace("|", "_").replace(" ", "-")
    args = orden_generador(camara, tipo, haz, snr, semilla)
    subprocess.run([sys.executable, str(menu.GENERADOR), *args, "--out-dir", str(carpeta)],
                   check=True, capture_output=True)
    verdad = json.loads((carpeta / "ground_truth.json").read_text(encoding="utf-8"))["frames"]
    ejecutor = menu.Ejecutor(camara, algoritmos(camara, tipo), False, buscar_estrellas=buscar_estrellas)
    filas = []
    for i, (_, img) in enumerate(menu.fotogramas_de(carpeta)):
        marcas = ejecutor.procesar(img)
        if i < DESDE:
            continue
        s = verdad[i].get("satellite")
        for alg, (estado, p) in marcas.items():
            confirmado = estado == "confirmado" and p is not None
            grupo, error = clasificar(confirmado, p, s, PLAN[camara]["tol"])
            filas.append([camara, alg, tipo, haz, snr, semilla, i,
                          None if not s else round(s["x"], 1), None if not s else round(s["y"], 1),
                          round(float(p[0]), 1) if confirmado else None,
                          round(float(p[1]), 1) if confirmado else None,
                          None if error is None else round(error, 2), grupo])
    shutil.rmtree(carpeta)
    return clave, filas


def cuenta(filas):
    n = defaultdict(int)
    for f in filas:
        n[f[-1]] += 1
    con_sat = sum(f[7] is not None for f in filas)
    return [n["VP"], n["VN"], n["FP"], n["FN"], len(filas), con_sat,
            n["VP"] / con_sat if con_sat else None, n["FP"] / len(filas) if filas else None]


def escribir_excel(filas, destino: Path) -> None:
    from openpyxl import Workbook
    from openpyxl.styles import Alignment, Font, PatternFill
    from openpyxl.utils import get_column_letter

    cifras = ["VP", "VN", "FP", "FN", "Fotogramas", "Con satélite", "Detección %", "Falsas alarmas %"]
    libro = Workbook()

    def hoja(nombre, cabecera, datos, anchos=None):
        h = libro.create_sheet(nombre)
        h.append(cabecera)
        for d in datos:
            h.append(d)
        for c in h[1]:
            c.font = Font(bold=True, color="FFFFFF")
            c.fill = PatternFill("solid", fgColor="1F4E78")
            c.alignment = Alignment(wrap_text=True, vertical="center")
        for i, titulo in enumerate(cabecera, 1):
            h.column_dimensions[get_column_letter(i)].width = (anchos or {}).get(titulo, max(9, len(titulo) + 3))
            if titulo.endswith("%"):
                for fila in h.iter_rows(min_row=2, min_col=i, max_col=i):
                    fila[0].number_format = "0.0%"
        h.freeze_panes = "A2"
        h.auto_filter.ref = h.dimensions
        return h

    def agrupar(*indices):
        g = defaultdict(list)
        for f in filas:
            g[tuple(f[i] for i in indices)].append(f)
        orden_alg = menu.ALG_RASA + ["colores_fijo"] + menu.ALG_585

        def clave(k):
            return tuple(orden_alg.index(v) if v in orden_alg else POSICIONES.index(v) if v in POSICIONES else v
                         for v in k)

        return [list(k) + cuenta(g[k]) for k in sorted(g, key=clave)]

    anchos = {"Algoritmo": 14, "Tipo de imagen": 17, "Posición del haz": 17}
    libro.remove(libro.active)
    hoja("Resumen", ["Cámara", "Algoritmo"] + cifras, agrupar(0, 1), anchos)
    hoja("Por SNR y zona", ["Cámara", "Algoritmo", "Posición del haz", "SNR"] + cifras, agrupar(0, 1, 3, 4), anchos)
    hoja("Por tipo de imagen", ["Cámara", "Algoritmo", "Tipo de imagen", "Posición del haz", "SNR"] + cifras,
         agrupar(0, 1, 2, 3, 4), anchos)
    hoja("Detalle", ["Cámara", "Algoritmo", "Tipo de imagen", "Posición del haz", "SNR", "Semilla", "Fotograma",
                     "Verdad X", "Verdad Y", "Detectado X", "Detectado Y", "Error px", "Grupo"], filas, anchos)
    leyenda = [
        ["VP", "Hay satélite y el algoritmo confirma en la posición correcta (RASA: 3 px; 585: 10 px)."],
        ["VN", "No hay satélite y el algoritmo no confirma nada."],
        ["FP", "Confirma algo donde no hay satélite (sin satélite, o a más distancia que la tolerancia)."],
        ["FN", "Hay satélite y el algoritmo no confirma nada."],
        ["Detección %", "VP / fotogramas con satélite."],
        ["Falsas alarmas %", "FP / fotogramas puntuados."],
        ["SNR 0", "Serie sin satélite (control de falsos positivos)."],
        ["SNR", "Pico del satélite dividido por el ruido del fondo, tal como lo define el generador."],
        ["Posición del haz", "sin: no hay haz; lejos: haz a un lado; cerca: punta junto al satélite; "
                             "dentro: el satélite está bajo el haz; punta: la punta sigue al satélite."],
        ["Fotogramas puntuados", f"Del {DESDE} al {FOTOGRAMAS - 1} de cada serie de {FOTOGRAMAS}."],
        ["Semillas", ", ".join(map(str, SEMILLAS))],
    ]
    hoja("Leyenda", ["Término", "Significado"], leyenda, {"Término": 22, "Significado": 100})
    libro.save(destino)


def main() -> None:
    ap = argparse.ArgumentParser(description="Batería sintética con tabla Excel.")
    ap.add_argument("salida", type=Path)
    ap.add_argument("--procesos", type=int, default=8)
    ap.add_argument("--camaras", nargs="+", choices=list(PLAN), default=list(PLAN))
    ap.add_argument("--haz-variable", action="store_true", help="585MC: color del haz distinto en cada serie")
    args = ap.parse_args()
    if args.haz_variable and args.camaras != ["585MC"]:
        ap.error("--haz-variable solo se usa con --camaras 585MC")
    sufijo = VARIABLE if args.haz_variable else ""
    args.salida.mkdir(parents=True, exist_ok=True)

    parcial = args.salida / "resultados.jsonl"
    huella.comprobar(parcial.with_suffix(".huella"), parcial.exists(), camaras=args.camaras, variable=args.haz_variable)
    hechas = {}
    if parcial.exists():
        for linea in parcial.read_text(encoding="utf-8").splitlines():
            d = json.loads(linea)
            hechas[d["clave"]] = d["filas"]

    with tempfile.TemporaryDirectory() as temporal:
        tareas = [(c, t + sufijo, h, q, s, temporal) for c in args.camaras for t in PLAN[c]["tipos"]
                  for h in POSICIONES for q in PLAN[c]["snr"] for s in SEMILLAS
                  if f"{c}|{t + sufijo}|{h}|{q:g}|{s}" not in hechas]
        print(f"{len(tareas)} series por hacer, {len(hechas)} ya hechas", flush=True)
        fallos = []
        with ProcessPoolExecutor(args.procesos) as ex, parcial.open("a", encoding="utf-8") as out:
            futuros = {ex.submit(una_serie, t): t for t in tareas}
            for n, f in enumerate(as_completed(futuros), 1):
                try:
                    clave, filas = f.result()
                except Exception as e:  # una serie rota no para la batería
                    fallos.append(f"{futuros[f][:5]}: {type(e).__name__}: {e}")
                    print("FALLO", fallos[-1], flush=True)
                    continue
                hechas[clave] = filas
                out.write(json.dumps({"clave": clave, "filas": filas}) + "\n")
                out.flush()
                if n % 20 == 0 or n == len(tareas):
                    print(f"{n}/{len(tareas)}", flush=True)

    todas = [f for filas in hechas.values() for f in filas]
    todas.sort(key=lambda f: (f[0], f[1], f[2], POSICIONES.index(f[3]), f[4], f[5], f[6]))
    destino = args.salida / "tabla_sinteticas.xlsx"
    escribir_excel(todas, destino)
    for camara in args.camaras:
        for alg in algoritmos(camara, camara + sufijo):
            vp, vn, fp, fn, total, con, det, fa = cuenta([f for f in todas if f[0] == camara and f[1] == alg])
            print(f"{camara:6s} {alg:11s} VP={vp:5d} VN={vn:5d} FP={fp:5d} FN={fn:5d} det={det:.1%} falsas={fa:.1%}")
    print(f"Excel: {destino}  ({len(fallos)} series fallidas)")


if __name__ == "__main__":
    main()
