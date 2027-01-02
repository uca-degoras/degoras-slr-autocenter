"""Compara por nombre los CSV de C++ (csv_cpp) y Python (csv_py) de todas las series."""
import csv
import sys
from pathlib import Path

TOL_PX = 1e-3
base = Path(r"C:\Users\javio\Desktop\python\deteccion_haz")
cpp_dir, py_dir = base / "csv_cpp", base / "csv_py"


def leer(ruta):
    with ruta.open(newline="", encoding="utf-8") as f:
        return {int(r["indice"]): r for r in csv.DictReader(f)}


nombres_cpp = {p.name for p in cpp_dir.glob("*.csv")}
nombres_py = {p.name for p in py_dir.glob("*.csv")}
comunes = sorted(nombres_cpp & nombres_py)

print(f"Series en C++: {len(nombres_cpp)}  en Python: {len(nombres_py)}  emparejadas: {len(comunes)}")
solo_cpp = sorted(nombres_cpp - nombres_py)
solo_py = sorted(nombres_py - nombres_cpp)
if solo_cpp:
    print("Solo en C++:", *solo_cpp, sep="\n  ")
if solo_py:
    print("Solo en Python:", *solo_py, sep="\n  ")
print()

total_dif = 0
for nombre in comunes:
    try:
        py = leer(py_dir / nombre)
        cpp = leer(cpp_dir / nombre)
    except Exception as e:
        print(f"{nombre}: no se pudo leer ({e})")
        total_dif += 1
        continue

    sin_pareja = len(set(py) ^ set(cpp))
    dif_visto = 0
    dif_punta = 0
    max_d = 0.0
    for i in set(py) & set(cpp):
        a, b = py[i], cpp[i]
        if a["visto"] != b["visto"]:
            dif_visto += 1
            continue
        if a["visto"] == "1":
            try:
                d = max(abs(float(a["x"]) - float(b["x"])), abs(float(a["y"]) - float(b["y"])))
            except ValueError:
                dif_punta += 1
                continue
            max_d = max(max_d, d)
            if d > TOL_PX:
                dif_punta += 1

    total_dif += dif_visto + dif_punta + sin_pareja
    estado = "OK" if (dif_visto + dif_punta + sin_pareja) == 0 else "DIFIERE"
    print(f"{estado:8} {nombre:60} fot={len(set(py) & set(cpp)):3}  "
          f"visto={dif_visto}  punta={dif_punta}  sin_pareja={sin_pareja}  max_dif={max_d:.6f}")

print()
print(f"Series que coinciden: {sum(1 for n in comunes)} comparadas, discrepancias totales: {total_dif}")