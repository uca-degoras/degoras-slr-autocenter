"""
Menú para las pruebas de detección de satélite (issue #27).

    python prototypes/python/prototipo_satelite/pruebas/menu_satelites.py

En cada pregunta, Intro acepta el valor entre corchetes. Ctrl+C vuelve al menú.
"""

from __future__ import annotations

import json
import math
import os
import shutil
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path

AQUI = Path(__file__).resolve().parent
REPO = AQUI.parents[3]
sys.path.insert(0, str(AQUI))

import pruebas_reales_rasa as reales  # noqa: E402
import satelite_585 as s585  # noqa: E402
import satelite_orientado as so  # noqa: E402

rc, sat, conv = reales.rc, reales.sat, reales.conv

PROTO = AQUI.parent
GENERADOR = AQUI / "generar_sinteticas_new.py"
DISCO = REPO.parent / "CopiaParcialDisco"
SALIDA = REPO / "output/menu"
CALIENTES = AQUI / "calientes_rasa.json"

ALG_RASA = ["actual", "resta", "dog", "hessiano", "combinado"]
ALG_585 = ["colores", "luminancia"]
FOTOGRAMAS = 30  # por serie sintética
DESDE = 12  # se puntúa desde este fotograma ('combinado' necesita ese arranque)

# cámara -> satélite (x, y), punta del haz relativa al satélite, tolerancia de acierto en px
CAMARAS = {
    "RASA": {"sat": (3060, 2110), "tol": 3.0,
             "haz": {"sin": None, "cerca": (10, 45), "dentro": (0, -150), "lejos": (640, 45), "punta": (0, 0)}},
    "585MC": {"sat": (1968, 1140), "tol": 10.0,
              "haz": {"sin": None, "cerca": (450, -200), "dentro": (0, -200), "lejos": (900, -200), "punta": (0, 0)}},
}


# ------------------------------------------------------------------ preguntas

def preguntar(texto: str, defecto: str = "") -> str:
    r = input(f"{texto}" + (f" [{defecto}]" if defecto else "") + ": ").strip().strip('"')
    return r or defecto


def elegir(texto: str, opciones: list[str], defecto: int = 1) -> str:
    print(texto)
    for i, o in enumerate(opciones, 1):
        print(f"  {i}) {o}")
    while True:
        r = preguntar("Opción", str(defecto))
        if r.isdigit() and 1 <= int(r) <= len(opciones):
            return opciones[int(r) - 1]
        print("No válida.")


def elegir_varios(texto: str, opciones: list[str]) -> list[str]:
    print(texto)
    for i, o in enumerate(opciones, 1):
        print(f"  {i}) {o}")
    while True:
        r = preguntar("Números separados por espacios, o 'todos'", "todos")
        if r == "todos":
            return list(opciones)
        partes = r.replace(",", " ").split()
        if partes and all(p.isdigit() and 1 <= int(p) <= len(opciones) for p in partes):
            return [opciones[int(p) - 1] for p in partes]
        print("No válido.")


# ------------------------------------------------------------------ datos

def argumentos_generador(camara: str, snr: float, haz: str, fotogramas: int, semilla: int) -> list[str]:
    c = CAMARAS[camara]
    x, y = c["sat"]
    a = ["--camera", camara, "--satellite-pos", str(x), str(y), "--satellite-snr", str(snr),
         "--num-frames", str(fotogramas), "--seed", str(semilla)]
    if camara == "RASA":
        a += "--satellite-vel 0.4 -0.2 --num-stars 1991 --field-vel -52 36 --star-trail-px 22 --star-peak-min 1.0 --saturate".split()
    else:
        a += "--satellite-vel 2 -1 --num-stars 0".split()
    if c["haz"][haz] is not None:
        dx, dy = c["haz"][haz]
        a += ["--laser-beam", "--beam-style", "cone", "--beam-tip", str(x + dx), str(y + dy), "--beam-angle", "90",
              "--laser-snr", "75" if camara == "RASA" else "60"]
        if haz == "punta":
            a += ["--beam-tip-offset", "0", "0"]  # la punta sigue al satélite
    return a


def generar(camara, snr, haz, fotogramas, semilla, destino: Path, callado=False) -> None:
    args = argumentos_generador(camara, snr, haz, fotogramas, semilla)
    subprocess.run([sys.executable, str(GENERADOR), *args, "--out-dir", str(destino)],
                   check=True, capture_output=callado)


def fotogramas_de(ruta: Path):
    """(nombre, imagen 2D) de una carpeta (PNG, FIT o AVI) o de un fichero suelto."""
    yield from sat.leer_fotogramas(sat.elegir_serie(ruta))


def buscar_series(camara: str) -> list[Path]:
    sinteticas = [p.parent for p in (SALIDA / "sinteticas").glob("*/ground_truth.json")]
    sinteticas += [p.parent for p in (REPO / "data").glob("*/*/ground_truth.json")]
    carpeta = DISCO / ("Celestron" if camara == "RASA" else "Rx") / "CapObj"
    reales_png = [s for s in carpeta.glob("*/*") if s.is_dir()
                  and any(g[0].suffix.lower() != ".avi" for g in sat.listar_series(s))]
    videos = list(carpeta.glob("*/*/*.AVI")) + list(carpeta.glob("*/*/*.avi"))
    propias = [s for s in sinteticas
               if json.loads((s / "ground_truth.json").read_text(encoding="utf-8")).get("camera", "RASA") == camara]
    return sorted(set(propias)) + sorted(reales_png) + sorted(set(videos))


def nombre_corto(p: Path) -> str:
    try:
        return str(p.relative_to(DISCO))
    except ValueError:
        return str(p.relative_to(REPO)) if p.is_relative_to(REPO) else str(p)


def pedir_serie(camara: str) -> Path | None:
    series = buscar_series(camara)
    for i, s in enumerate(series, 1):
        print(f"  {i:3d}) {nombre_corto(s)}")
    r = preguntar("Número de serie, o una ruta propia (carpeta o fichero: PNG, FIT o AVI)")
    if r.isdigit() and 1 <= int(r) <= len(series):
        return series[int(r) - 1]
    p = Path(r) if Path(r).is_absolute() else REPO / r
    if r and p.exists():
        return p
    print("No existe.")
    return None


# ------------------------------------------------------------------ ejecutar detectores

def leer_calientes(ruta: Path = CALIENTES):
    return [tuple(p) for p in json.loads(ruta.read_text(encoding="utf-8"))] if ruta.exists() else []


class Ejecutor:
    """Pasa cada fotograma por los algoritmos elegidos y devuelve {nombre: (estado, posición)}."""

    def __init__(self, camara: str, algoritmos: list[str], usar_calientes: bool, k_haz: float = 7.0,
                 buscar_estrellas=None, mapa: Path = CALIENTES):
        calientes = leer_calientes(mapa) if usar_calientes else []
        self.camara = camara
        self.dets = {}
        for a in algoritmos:
            if camara == "585MC" and a == "colores_fijo":  # color del láser fijo, como antes de estimarlo
                self.dets[a] = s585.Detector585(s585.Config585(estimar_color=False))
            elif camara == "585MC":
                self.dets[a] = s585.Detector585(localizar_haz=s585.sin_haz if a == "luminancia" else None)
            elif a == "detector":  # DetectorOrientado, el elegido (no la variante de convolución)
                self.dets[a] = so.DetectorOrientado(sat.Config(), calientes)
            elif a == "combinado":
                self.dets[a] = rc.DetectorCombinado(k_haz, calientes=calientes)
            else:
                self.dets[a] = sat.DetectorSatelite(sat.Config(), calientes, conv.funcion_deteccion(a),
                                                    buscar_estrellas)

    def procesar(self, img) -> dict:
        marcas = {}
        for nombre, det in self.dets.items():
            if nombre == "combinado":
                confirmado, p = det.procesar(img)
                marcas[nombre] = ("buscando" if p is None else "confirmado" if confirmado else "candidato", p)
            else:
                marcas[nombre] = self._marca(det.procesar(img))
        return marcas

    @staticmethod
    def _marca(r):
        if r.x is None or not r.medida_nueva:
            return r.estado, None
        return ("confirmado" if r.estado == "siguiendo" else "candidato"), (r.x, r.y)


def puntuar(marcas_por_fotograma, verdad, tol: float, desde: int, algoritmo: str):
    """(aciertos, falsos, total, error mediano) sobre los fotogramas confirmados a partir de 'desde'."""
    errores, falsos, total = [], 0, 0
    for i, marcas in enumerate(marcas_por_fotograma):
        if i < desde:
            continue
        total += 1
        estado, p = marcas[algoritmo]
        if estado != "confirmado":
            continue
        s = verdad[i].get("satellite")
        d = math.dist(p, (s["x"], s["y"])) if s else None
        if d is not None and d <= tol:
            errores.append(d)
        else:
            falsos += 1
    mediana = sorted(errores)[len(errores) // 2] if errores else None
    return len(errores), falsos, total, mediana


# ------------------------------------------------------------------ opciones del menú

def op_generar() -> None:
    camara = elegir("Cámara", list(CAMARAS))
    snr = float(preguntar("SNR del satélite (0 = sin satélite)", "8" if camara == "RASA" else "2"))
    haz = elegir("Posición del haz respecto al satélite", list(CAMARAS[camara]["haz"]))
    n = int(preguntar("Fotogramas", str(FOTOGRAMAS)))
    semilla = int(preguntar("Semilla", "102"))
    destino = SALIDA / "sinteticas" / f"{camara}_{haz}_snr{snr:g}_s{semilla}_n{n}"
    generar(camara, snr, haz, n, semilla, destino)
    print(f"Serie creada en {destino}. Ya aparece en la opción 2.")


def op_probar() -> None:
    camara = elegir("Cámara", list(CAMARAS))
    serie = pedir_serie(camara)
    if serie is None:
        return
    algoritmos = elegir_varios("Algoritmos", ALG_RASA if camara == "RASA" else ALG_585)
    gt = serie / "ground_truth.json" if serie.is_dir() else None
    verdad = json.loads(gt.read_text(encoding="utf-8"))["frames"] if gt and gt.exists() else None
    calientes = camara == "RASA" and verdad is None and preguntar("¿Usar mapa de píxeles calientes? s/n", "s") == "s"
    maximo = int(preguntar("Máximo de fotogramas", "30"))
    imagenes = preguntar("¿Guardar imágenes con las detecciones? s/n", "s") == "s"
    if camara == "RASA" and "combinado" in algoritmos:
        print("Aviso: 'combinado' necesita al menos 10 fotogramas y no ha pasado el control de falsos positivos.")

    nombre = serie.stem if serie.is_file() else f"{serie.parent.name}_{serie.name}"
    destino = SALIDA / "pruebas" / f"{nombre}_{time.strftime('%H%M%S')}"
    destino.mkdir(parents=True, exist_ok=True)
    ejecutor = Ejecutor(camara, algoritmos, calientes)
    historial = []
    print("\nfotograma  " + "".join(f"{a:22s}" for a in algoritmos))
    for i, (_, img) in enumerate(fotogramas_de(serie)):
        if i >= maximo:
            break
        marcas = ejecutor.procesar(img)
        historial.append(marcas)
        celdas = []
        for a in algoritmos:
            estado, p = marcas[a]
            celdas.append("-" if p is None else f"({p[0]:.0f},{p[1]:.0f})" + ("" if estado == "confirmado" else "?"))
        print(f"{i:9d}  " + "".join(f"{c:22s}" for c in celdas))
        if imagenes and camara == "RASA":
            reales.dibujar(img, {("zonas" if a == "combinado" else a): m for a, m in marcas.items()},
                           f"{nombre}  fotograma {i}", destino / f"f{i:03d}.png")
        elif imagenes:
            for a, det in ejecutor.dets.items():
                estado, p = marcas[a]
                if det.ultima is not None:
                    r = s585.Resultado585(i, "", x=p[0] if p else None, y=p[1] if p else None)
                    s585.guardar_vista(det, r, destino / f"f{i:03d}_{a}.png")
    print("\n'?' = candidato sin confirmar. '-' = nada.")
    if camara == "RASA" and "combinado" in algoritmos and imagenes:
        print("En las imágenes, 'combinado' sale con el color de 'zonas'.")

    if verdad:
        tol, desde = CAMARAS[camara]["tol"], min(DESDE, len(historial) * 2 // 3)
        print(f"\nContra la verdad (fotogramas {desde} a {len(historial) - 1}, acierto a {tol:g} px):")
        for a in algoritmos:
            ok, falsos, total, med = puntuar(historial, verdad, tol, desde, a)
            print(f"  {a:12s} aciertos {ok}/{total}  falsos {falsos}" + (f"  error mediano {med:.2f} px" if med is not None else ""))
    if imagenes:
        print(f"Imágenes en {destino}")


def _una_serie(tarea):
    camara, snr, haz, semilla, n, algoritmos, temporal = tarea
    carpeta = Path(temporal) / f"{haz}_{snr:g}_{semilla}"
    generar(camara, snr, haz, n, semilla, carpeta, callado=True)
    verdad = json.loads((carpeta / "ground_truth.json").read_text(encoding="utf-8"))["frames"]
    ejecutor = Ejecutor(camara, algoritmos, False)
    historial = [ejecutor.procesar(img) for _, img in fotogramas_de(carpeta)]
    shutil.rmtree(carpeta)
    tol, desde = CAMARAS[camara]["tol"], min(DESDE, n * 2 // 3)
    return haz, snr, semilla, {a: puntuar(historial, verdad, tol, desde, a) for a in algoritmos}


def op_comparar() -> None:
    camara = elegir("Cámara", list(CAMARAS))
    algoritmos = elegir_varios("Algoritmos", ALG_RASA if camara == "RASA" else ALG_585)
    posiciones = elegir_varios("Posiciones del haz", list(CAMARAS[camara]["haz"]))
    defecto = "0 4 6 8 10 15" if camara == "RASA" else "0 0.5 1 2 4"
    snrs = [float(v) for v in preguntar("SNR (incluye 0 para medir falsos sin satélite)", defecto).split()]
    semillas = [int(v) for v in preguntar("Semillas", "102 1 2").split()]
    n = int(preguntar("Fotogramas por serie", str(FOTOGRAMAS)))
    total = len(posiciones) * len(snrs) * len(semillas)
    print(f"{total} series. Con la RASA puede tardar bastantes minutos.")
    if preguntar("¿Empezar? s/n", "s") != "s":
        return

    SALIDA.mkdir(parents=True, exist_ok=True)
    informe = SALIDA / f"comparacion_{camara}_{time.strftime('%Y%m%d_%H%M%S')}.md"
    informe.write_text(f"# Comparación {camara}\n\nUna línea por serie según termina.\n\n"
                       "| haz | SNR | semilla | algoritmo | aciertos | falsos | de | error px |\n"
                       "|---|---|---|---|---|---|---|---|\n", encoding="utf-8")
    filas = []
    with tempfile.TemporaryDirectory() as temporal, ProcessPoolExecutor(min(6, os.cpu_count() or 2)) as ex:
        tareas = [(camara, q, p, s, n, algoritmos, temporal) for p in posiciones for q in snrs for s in semillas]
        for f in as_completed([ex.submit(_una_serie, t) for t in tareas]):
            haz, snr, semilla, res = f.result()
            filas.append((haz, snr, res))
            with informe.open("a", encoding="utf-8") as out:  # se guarda ya, por si se corta
                for a, (ok, falsos, tot, med) in res.items():
                    out.write(f"| {haz} | {snr:g} | {semilla} | {a} | {ok} | {falsos} | {tot} | "
                              f"{'-' if med is None else f'{med:.2f}'} |\n")
            print(f"  {len(filas)}/{total}", flush=True)

    resumen = ["\n## Resumen: aciertos / falsos (de fotogramas puntuados)\n"]
    for p in posiciones:
        resumen.append(f"\n### Haz: {p}\n\n| SNR | " + " | ".join(algoritmos) + " |\n|" + "---|" * (len(algoritmos) + 1) + "\n")
        for q in snrs:
            celdas = []
            for a in algoritmos:
                v = [r[a] for h, s, r in filas if h == p and s == q]
                celdas.append(f"{sum(x[0] for x in v)} / {sum(x[1] for x in v)} (de {sum(x[2] for x in v)})")
            resumen.append(f"| {q:g} | " + " | ".join(celdas) + " |\n")
    with informe.open("a", encoding="utf-8") as out:
        out.write("".join(resumen))
    print("".join(resumen))
    print(f"Informe en {informe}")


def correr(*args) -> None:
    subprocess.run([sys.executable, *map(str, args)], cwd=REPO, env={**os.environ, "PYTHONUTF8": "1"})


def op_informe_rasa() -> None:
    correr(AQUI / "pruebas_reales_rasa.py", DISCO / "Celestron/CapObj",
           "--k-haz", preguntar("Umbral del hessiano por zonas", "7"))


def op_585_todas() -> None:
    carpeta = DISCO / "Rx/CapObj"
    for s in sorted(p for p in carpeta.glob("*/*") if p.is_dir() and sat.listar_series(p)):
        print(f"== {s.parent.name} {s.name}")
        correr(PROTO / "satelite_585.py", s, "--recortes", SALIDA / "585")
    print(f"Imágenes en {SALIDA / '585'}")


def op_marcar() -> None:
    serie = preguntar("Carpeta (serie o raíz con series)", str(DISCO / "Celestron/CapObj"))
    correr(PROTO / "marcar_detecciones.py", serie)


def op_tests() -> None:
    cual = elegir("Prueba", ["tests unitarios", "error de centroide", "batería sintética (evaluar_sinteticas)"])
    if cual == "tests unitarios":
        correr(PROTO / "test_satelite_estatico.py")
    elif cual == "error de centroide":
        correr(PROTO / "test_satelite_estatico.py", "errores")
    else:
        correr(PROTO / "evaluar_sinteticas.py", preguntar("Carpeta", "data/sinteticas_6248"))


def op_calientes() -> None:
    pinf = preguntar("Carpeta PINF (la que contiene Celestron y Rx)", str(DISCO))
    sueltos = preguntar("Carpeta de los vídeos grandes sueltos", pinf)
    correr(AQUI / "mapa_calientes_todo.py", pinf, sueltos, "--salida", CALIENTES)  # suma al mapa actual


MENU = [
    ("Generar una serie sintética", op_generar),
    ("Probar algoritmos en una serie o vídeo (real o sintético)", op_probar),
    ("Comparar algoritmos en sintéticas (tabla por SNR y posición del haz)", op_comparar),
    ("Informe de la RASA sobre todas las series reales", op_informe_rasa),
    ("Detector 585 sobre todas las series reales", op_585_todas),
    ("Marcar detecciones en imágenes (detector nuevo o antiguo)", op_marcar),
    ("Tests del código (unitarios, centroide, batería)", op_tests),
    ("Reconstruir el mapa de píxeles calientes de la RASA", op_calientes),
]


def main() -> None:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    while True:
        print("\n=== Pruebas de detección de satélite ===")
        for i, (texto, _) in enumerate(MENU, 1):
            print(f"  {i}) {texto}")
        print("  0) Salir")
        try:
            r = input("Opción: ").strip()
        except (EOFError, KeyboardInterrupt):
            return
        if r == "0":
            return
        if not (r.isdigit() and 1 <= int(r) <= len(MENU)):
            continue
        try:
            MENU[int(r) - 1][1]()
        except (KeyboardInterrupt, EOFError):
            print("\nCancelado.")
        except Exception as e:  # el menú no se cierra por un fallo en una prueba
            print(f"Error: {type(e).__name__}: {e}")


if __name__ == "__main__":
    main()
