"""Vuelca el resultado por fotograma del detector Python (referencia para la comparación con C++)."""
import csv
import sys
from pathlib import Path

import deteccion_haz as dh

carpeta = Path(sys.argv[1])
camara = dh.TipoCamara(sys.argv[2])          # "585MC" o "RASA"
salida = Path(sys.argv[3])

ficheros = sorted(carpeta.glob("*.png"))
with salida.open("w", newline="") as f:
    w = csv.writer(f)
    w.writerow(["indice", "visto", "x", "y"])
    for i, ruta in enumerate(ficheros):
        r = dh.detectar_haz_verde(ruta, tipo=camara)
        if r is False:
            w.writerow([i, 0, "", ""])
        else:
            punta, _ = r
            w.writerow([i, 1, f"{punta['x']:.6f}", f"{punta['y']:.6f}"])
print(f"{len(ficheros)} fotogramas -> {salida}")