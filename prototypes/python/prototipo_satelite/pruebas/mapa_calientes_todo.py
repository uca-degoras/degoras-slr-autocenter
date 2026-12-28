"""
Mapa de píxeles calientes de la RASA con todos los formatos (PNG, FIT y AVI, incluidos los
vídeos grandes sueltos), SUMADO al mapa que ya hay. Guarda antes una copia del anterior.

  python prototypes/python/prototipo_satelite/pruebas/mapa_calientes_todo.py <carpeta PINF> <carpeta de vídeos sueltos> [--salida prototypes/python/prototipo_satelite/pruebas/calientes_rasa.json]
"""

from __future__ import annotations

import argparse
import json
import shutil
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import detecciones_reales as dr  # noqa: E402

sat = dr.sat
AQUI = Path(__file__).resolve().parent


def main() -> None:
    ap = argparse.ArgumentParser(description="Mapa de píxeles calientes con todos los formatos.")
    ap.add_argument("pinf", type=Path)
    ap.add_argument("sueltos", type=Path)
    ap.add_argument("--salida", type=Path, default=AQUI / "calientes_rasa.json")
    args = ap.parse_args()

    raiz = args.pinf / "Celestron"
    if (raiz / "CapObj").is_dir():  # estructura del disco del ROA
        raiz = raiz / "CapObj"
    if not raiz.is_dir() or not any(sat.listar_series(s) for o in raiz.iterdir() if o.is_dir()
                                    for s in o.iterdir() if s.is_dir()):
        sys.exit(f"No hay series en {raiz}/<objetivo>/<sesión>/: no se toca el mapa.")
    extra: dict[str, list[list[Path]]] = {}
    for s in dr.buscar_series(args.pinf, args.sueltos):
        if s["cam"] == "Celestron" and s["tipo"] == "avi" and s["rutas"][0].parent == args.sueltos:
            if s["partes"][0] != "sin_identificar":
                extra.setdefault(s["partes"][0], []).append(s["rutas"])
    print(f"vídeos sueltos añadidos: {sum(map(len, extra.values()))}", flush=True)

    nuevos = set(sat.construir_mapa_calientes(raiz, sat.Config(), extra))
    viejos = set()
    if args.salida.exists():
        viejos = {tuple(p) for p in json.loads(args.salida.read_text(encoding="utf-8"))}
        copia = args.salida.with_name(args.salida.stem + "_anterior.json")
        if not copia.exists():
            shutil.copy2(args.salida, copia)
    total = sorted(viejos | nuevos)
    args.salida.parent.mkdir(parents=True, exist_ok=True)
    args.salida.write_text(json.dumps(total), encoding="utf-8")
    print(f"anterior {len(viejos)} | con todos los formatos {len(nuevos)} | añadidos {len(nuevos - viejos)} | total {len(total)}")
    print("incluye (3065,2008):", (3065, 2008) in total)
    print("añadidos a menos de 60 px de (3057,2112), donde suele estar el objetivo:",
          sorted(p for p in nuevos - viejos if (p[0] - 3057) ** 2 + (p[1] - 2112) ** 2 <= 3600))


if __name__ == "__main__":
    main()
