"""
Como detecciones_reales.py, pero solo la RASA y los algoritmos de --algoritmos (por defecto 'orientado',
con SNR 7 dentro del haz).
La salida va en su propia carpeta para no pisar los registros de la pasada anterior.
Sin el arreglo del haz lejos, igual que los demás algoritmos en aquella pasada.

  python prototypes/python/prototipo_satelite/pruebas/detecciones_reales_orientado.py <carpeta PINF> <vídeos sueltos> <salida> [--procesos 7]

Cada serie terminada deja un CSV en <salida>/registro: al relanzar, esas se saltan.
"""

from __future__ import annotations

import argparse
import sys
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import detecciones_reales as dr  # noqa: E402
import huella  # noqa: E402


def procesar(tarea):
    serie, salida, algoritmos, mapa = tarea
    dr.menu.ALG_RASA = algoritmos
    dr.menu.conv.K_HAZ = 7
    return dr.procesar_serie((serie, salida, mapa))


def main() -> None:
    ap = argparse.ArgumentParser(description="'orientado' sobre todos los datos reales de la RASA.")
    ap.add_argument("pinf", type=Path)
    ap.add_argument("sueltos", type=Path)
    ap.add_argument("salida", type=Path)
    ap.add_argument("--procesos", type=int, default=7)
    ap.add_argument("--algoritmos", nargs="+", default=["orientado"])
    ap.add_argument("--calientes", type=Path, default=dr.menu.CALIENTES)
    args = ap.parse_args()
    if not args.calientes.is_file():
        ap.error(f"no existe el mapa {args.calientes}")

    series = [s for s in dr.buscar_series(args.pinf, args.sueltos) if s["cam"] == "Celestron"]
    (args.salida / "registro").mkdir(parents=True, exist_ok=True)
    huella.comprobar(args.salida / "registro" / "huella", any((args.salida / "registro").glob("*.csv")),
                     algoritmos=args.algoritmos, calientes=dr.menu.leer_calientes(args.calientes))
    pendientes = [s for s in series if not (args.salida / "registro" / f"{dr.nombre_serie(s)}.csv").exists()]
    pendientes.sort(key=lambda s: sum(p.stat().st_size for p in s["rutas"]), reverse=True)
    print(f"{len(pendientes)} series por hacer de {len(series)}", flush=True)
    fallos = []
    with ProcessPoolExecutor(args.procesos) as ex:
        futuros = {ex.submit(procesar, (s, args.salida, args.algoritmos, args.calientes)): s for s in pendientes}
        for n, f in enumerate(as_completed(futuros), 1):
            try:
                nombre, cuantos = f.result()
                print(f"{n}/{len(pendientes)} {nombre}: {cuantos} fotogramas", flush=True)
            except Exception as e:  # una serie rota no para el resto
                fallos.append(dr.nombre_serie(futuros[f]))
                print(f"FALLO {fallos[-1]}: {type(e).__name__}: {e}", flush=True)
    dr.informe(args.salida)
    print(f"Terminado. {len(fallos)} series fallidas.")


if __name__ == "__main__":
    main()
