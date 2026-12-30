"""
PRUEBA - RASA, kernel 'orientado': exige más SNR a las manchas DENTRO del haz y mide cuánto
bajan las falsas alarmas y cuánta detección se pierde. Usa semillas distintas de las de
comparar_kernels.py. Satélite sorteado a <=150 px del centro, con el arreglo del haz lejos.

  python prototypes/python/prototipo_satelite/pruebas/barrido_umbral_orientado.py <informe.md> [--procesos 7]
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

menu, sat, conv = bat.menu, bat.menu.sat, bat.menu.conv
UMBRALES = ("actual", 5, 7, 9, 12)  # actual = sin orientado; 5 = orientado sin umbral extra
SNRS = (0, 6, 8, 10, 15)
SEMILLAS = (3, 4, 5, 6)


def una(tarea):
    haz, snr, semilla, temporal = tarea
    rng = np.random.default_rng([semilla, int(snr * 10), bat.POSICIONES.index(haz)])
    r, a = 150 * math.sqrt(rng.uniform()), rng.uniform(0, 2 * math.pi)
    x, y = 3060 + r * math.cos(a), 2110 + r * math.sin(a)

    carpeta = Path(temporal) / f"{haz}_{snr}_{semilla}"
    orden = menu.argumentos_generador("RASA", snr, haz, bat.FOTOGRAMAS, semilla)
    orden += ["--satellite-pos", f"{x:.1f}", f"{y:.1f}"]
    desplazamiento = menu.CAMARAS["RASA"]["haz"][haz]
    if desplazamiento:
        orden += ["--beam-tip", f"{x + desplazamiento[0]:.1f}", f"{y + desplazamiento[1]:.1f}"]
    subprocess.run([sys.executable, str(menu.GENERADOR), *orden, "--out-dir", str(carpeta)],
                   check=True, capture_output=True)
    verdad = json.loads((carpeta / "ground_truth.json").read_text(encoding="utf-8"))["frames"]
    detectores = {k: sat.DetectorSatelite(
        sat.Config(), [], conv.funcion_deteccion("actual") if k == "actual" else conv.funcion_deteccion("orientado", k),
        arreglo.posiciones_sin_haz) for k in UMBRALES}
    filas = []
    for i, (_, img) in enumerate(menu.fotogramas_de(carpeta)):
        for k, det in detectores.items():
            estado, p = menu.Ejecutor._marca(det.procesar(img))
            if i >= bat.DESDE:
                grupo, _ = bat.clasificar(estado == "confirmado" and p is not None, p,
                                          verdad[i].get("satellite"), 3.0)
                filas.append((k, grupo))
    for f in carpeta.iterdir():
        f.unlink()
    return filas


def main() -> None:
    ap = argparse.ArgumentParser(description="Barrido del umbral dentro del haz (orientado).")
    ap.add_argument("informe", type=Path)
    ap.add_argument("--procesos", type=int, default=7)
    args = ap.parse_args()
    args.informe.parent.mkdir(parents=True, exist_ok=True)
    parcial = args.informe.with_suffix(".jsonl")  # una línea por serie: al relanzar, continúa
    huella.comprobar(args.informe.with_suffix(".huella"), parcial.exists())
    hechas = {}
    if parcial.exists():
        for linea in parcial.read_text(encoding="utf-8").splitlines():
            d = json.loads(linea)
            hechas[tuple(d["serie"])] = d["filas"]
    with tempfile.TemporaryDirectory() as temporal, ProcessPoolExecutor(args.procesos) as ex:
        tareas = [(h, q, s, temporal) for h in bat.POSICIONES for q in SNRS for s in SEMILLAS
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

    cuenta = defaultdict(lambda: defaultdict(int))  # (k, haz, snr) -> grupo -> n
    for (haz, snr, _), filas in hechas.items():
        for k, grupo in filas:
            cuenta[k, haz, snr][grupo] += 1
    out = ["# Umbral dentro del haz, kernel 'orientado' (RASA, sintéticas)\n\n",
           f"{len(hechas)} series. Celdas: % detectado / % falsas alarmas. SNR 0 = sin satélite. 5 = sin cambio.\n"]
    for haz in bat.POSICIONES:
        out.append(f"\n## Haz: {haz}\n\n| SNR | " + " | ".join(map(str, UMBRALES)) + " |\n|" + "---|" * (len(UMBRALES) + 1) + "\n")
        for snr in SNRS:
            celdas = []
            for k in UMBRALES:
                c = cuenta[k, haz, snr]
                total = sum(c.values()) or 1
                det = "-" if snr == 0 else f"{100 * c['VP'] / total:.0f}"
                celdas.append(f"{det} / {100 * c['FP'] / total:.0f}")
            out.append(f"| {snr} | " + " | ".join(celdas) + " |\n")
    out.append("\n## Total\n\n| Umbral | Detección % | Falsas alarmas % |\n|---|---|---|\n")
    for k in UMBRALES:
        vp = sum(c["VP"] for kk, c in cuenta.items() if kk[0] == k)
        fp = sum(c["FP"] for kk, c in cuenta.items() if kk[0] == k)
        con = sum(sum(c.values()) for kk, c in cuenta.items() if kk[0] == k and kk[2] > 0)
        tot = sum(sum(c.values()) for kk, c in cuenta.items() if kk[0] == k)
        out.append(f"| {k} | {100 * vp / con:.1f} | {100 * fp / tot:.1f} |\n")
    args.informe.write_text("".join(out), encoding="utf-8")
    print("".join(out))


if __name__ == "__main__":
    main()
