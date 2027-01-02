"""Compara los CSV del Python y del C++ fotograma a fotograma."""
import csv
import sys

TOL_PX = 1e-3   # los dos usan double; la diferencia debería ser de redondeo

def leer(ruta):
    with open(ruta, newline="") as f:
        return {int(r["indice"]): r for r in csv.DictReader(f)}

py = leer(sys.argv[1])
cpp = leer(sys.argv[2])
faltan = set(py) ^ set(cpp)
diferencias = []
max_d = 0.0
for i in sorted(set(py) & set(cpp)):
    a, b = py[i], cpp[i]
    if a["visto"] != b["visto"]:
        diferencias.append((i, "visto", a["visto"], b["visto"]))
        continue
    if a["visto"] == "1":
        d = max(abs(float(a["x"]) - float(b["x"])), abs(float(a["y"]) - float(b["y"])))
        max_d = max(max_d, d)
        if d > TOL_PX:
            diferencias.append((i, "punta", d, ""))

print(f"Fotogramas comparados: {len(set(py) & set(cpp))}, sin pareja: {len(faltan)}")
print(f"Diferencia máxima de punta: {max_d:.6f} px")
print(f"Discrepancias: {len(diferencias)}")
for d in diferencias[:20]:
    print("  ", d)