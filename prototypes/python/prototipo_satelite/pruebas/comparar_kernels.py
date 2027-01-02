"""
PRUEBA - RASA: contrasta los kernels que ya había (resta, dog, hessiano) con los dos nuevos
(adaptado, orientado), con 'actual' como referencia. El satélite NO está en el centro de
búsqueda: se sortea en un radio de 150 px, y el haz se coloca respecto a él.

  python prototypes/python/prototipo_satelite/pruebas/comparar_kernels.py <informe.md> [--procesos 7] [--sin-arreglo]

Todos usan el arreglo del haz lejos (rasa_sin_haz_en_campo.py) salvo con --sin-arreglo.
"""

from __future__ import annotations

import argparse
import json
import math
import subprocess
import sys
import tempfile
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bateria_sinteticas as bat  # noqa: E402
import huella  # noqa: E402
import rasa_sin_haz_en_campo as arreglo  # noqa: E402

menu, sat = bat.menu, bat.menu.sat
ALGORITMOS = ["actual", "resta", "dog", "hessiano", "adaptado", "orientado"]
SNRS = (0, 6, 8, 10, 15)
SEMILLAS = (102, 1, 2)


def una(tarea):
    haz, snr, semilla, con_arreglo, temporal = tarea
    rng = np.random.default_rng([semilla, int(snr * 10), bat.POSICIONES.index(haz)])
    r, a = 150 * math.sqrt(rng.uniform()), rng.uniform(0, 2 * math.pi)
    x, y = 3060 + r * math.cos(a), 2110 + r * math.sin(a)

    carpeta = Path(temporal) / f"{haz}_{snr}_{semilla}"
    orden = menu.argumentos_generador("RASA", snr, haz, bat.FOTOGRAMAS, semilla)
    orden += ["--satellite-pos", f"{x:.1f}", f"{y:.1f}"]  # argparse se queda con el último
    desplazamiento = menu.CAMARAS["RASA"]["haz"][haz]
    if desplazamiento:
        orden += ["--beam-tip", f"{x + desplazamiento[0]:.1f}", f"{y + desplazamiento[1]:.1f}"]
    subprocess.run([sys.executable, str(menu.GENERADOR), *orden, "--out-dir", str(carpeta)],
                   check=True, capture_output=True)
    verdad = json.loads((carpeta / "ground_truth.json").read_text(encoding="utf-8"))["frames"]
    ejecutor = menu.Ejecutor("RASA", ALGORITMOS, False,
                             buscar_estrellas=arreglo.posiciones_sin_haz if con_arreglo else None)
    filas = []
    for i, (_, img) in enumerate(menu.fotogramas_de(carpeta)):
        marcas = ejecutor.procesar(img)
        if i < bat.DESDE:
            continue
        s = verdad[i].get("satellite")
        for alg, (estado, p) in marcas.items():
            grupo, _ = bat.clasificar(estado == "confirmado" and p is not None, p, s, 3.0)
            filas.append((alg, haz, snr, s is not None, grupo))
    for f in carpeta.iterdir():
        f.unlink()
    return filas


def main() -> None:
    ap = argparse.ArgumentParser(description="Comparación de kernels en la RASA.")
    ap.add_argument("informe", type=Path)
    ap.add_argument("--procesos", type=int, default=7)
    ap.add_argument("--sin-arreglo", action="store_true")
    args = ap.parse_args()
    cuenta = defaultdict(lambda: defaultdict(int))  # (alg, haz, snr) -> grupo -> n
    args.informe.parent.mkdir(parents=True, exist_ok=True)
    parcial = args.informe.with_suffix(".jsonl")  # una línea por serie: al relanzar, continúa
    huella.comprobar(args.informe.with_suffix(".huella"), parcial.exists(), sin_arreglo=args.sin_arreglo)
    hechas = {}
    if parcial.exists():
        for linea in parcial.read_text(encoding="utf-8").splitlines():
            d = json.loads(linea)
            hechas[tuple(d["serie"])] = d["filas"]
    with tempfile.TemporaryDirectory() as temporal, ProcessPoolExecutor(args.procesos) as ex:
        tareas = [(h, q, s, not args.sin_arreglo, temporal) for h in bat.POSICIONES for q in SNRS for s in SEMILLAS
                  if (h, q, s) not in hechas]
        print(f"{len(tareas)} series por hacer, {len(hechas)} ya hechas", flush=True)
        futuros = {ex.submit(una, t): t for t in tareas}
        with parcial.open("a", encoding="utf-8") as registro:
            for n, f in enumerate(as_completed(futuros), 1):
                try:
                    hechas[futuros[f][:3]] = filas = f.result()
                    registro.write(json.dumps({"serie": futuros[f][:3], "filas": filas}) + "\n")
                    registro.flush()
                except Exception as e:
                    print("FALLO", futuros[f][:3], type(e).__name__, e, flush=True)
                if n % 10 == 0:
                    print(f"{n}/{len(tareas)}", flush=True)
    for filas in hechas.values():
        for alg, haz, snr, _, grupo in filas:
            cuenta[alg, haz, snr][grupo] += 1

    out = ["# Kernels en la RASA (sintéticas, satélite descentrado)\n\n",
           "Celdas: % de fotogramas detectados (SNR > 0) / % de falsas alarmas. SNR 0 = sin satélite.\n"]
    for haz in bat.POSICIONES:
        out.append(f"\n## Haz: {haz}\n\n| SNR | " + " | ".join(ALGORITMOS) + " |\n|" + "---|" * (len(ALGORITMOS) + 1) + "\n")
        for snr in SNRS:
            celdas = []
            for alg in ALGORITMOS:
                c = cuenta[alg, haz, snr]
                total = sum(c.values()) or 1
                det = "-" if snr == 0 else f"{100 * c['VP'] / total:.0f}"
                celdas.append(f"{det} / {100 * c['FP'] / total:.0f}")
            out.append(f"| {snr} | " + " | ".join(celdas) + " |\n")
    out.append("\n## Total\n\n| Algoritmo | Detección % | Falsas alarmas % |\n|---|---|---|\n")
    for alg in ALGORITMOS:
        vp = sum(c["VP"] for k, c in cuenta.items() if k[0] == alg)
        fp = sum(c["FP"] for k, c in cuenta.items() if k[0] == alg)
        con = sum(sum(c.values()) for k, c in cuenta.items() if k[0] == alg and k[2] > 0)
        tot = sum(sum(c.values()) for k, c in cuenta.items() if k[0] == alg)
        out.append(f"| {alg} | {100 * vp / con:.1f} | {100 * fp / tot:.1f} |\n")
    args.informe.write_text("".join(out), encoding="utf-8")
    print("".join(out))


if __name__ == "__main__":
    main()
