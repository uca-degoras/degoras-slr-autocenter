"""
PRUEBA - pasa los algoritmos de la RASA por las series reales y genera un informe e imágenes
con las detecciones rodeadas. No hay posición verdadera: el informe dice QUÉ marca cada
algoritmo y si coinciden entre sí, no si aciertan.

Uso (desde la raíz del repositorio):
  python prototypes/python/prototipo_satelite/pruebas/pruebas_reales_rasa.py ../CopiaParcialDisco/Celestron/CapObj [--k-haz 7]
Salida: out/rasaReal/reporte.md y out/rasaReal/<objetivo>_<sesión>/f<N>.png
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from collections import deque
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

AQUI = Path(__file__).resolve().parent
RAIZ = AQUI.parents[3]
sys.path.insert(0, str(AQUI))
import rasa_combinado as rc  # noqa: E402

sat, conv = rc.sat, rc.conv

# nombre: (color, radio del círculo)
ESTILO = {
    "actual": ((0, 255, 0), 14),
    "resta": ((0, 255, 255), 19),
    "dog": ((255, 0, 255), 24),
    "hessiano": ((255, 60, 60), 29),
    "zonas": ((255, 220, 0), 34),
}


def dibujar(raw: np.ndarray, marcas: dict, titulo: str, destino: Path) -> None:
    """Recorte de la zona de búsqueda con un círculo por algoritmo y ampliaciones a la derecha."""
    cfg = sat.Config()
    roi, x0, y0 = sat.recortar_roi(raw, cfg)
    lo, hi = np.percentile(roi, (1, 99.7))
    gris = np.clip((roi.astype(np.float32) - lo) / max(hi - lo, 1) * 255, 0, 255).astype(np.uint8)
    alto, ancho = gris.shape
    lienzo = Image.new("RGB", (ancho + 320, alto + 40), (20, 20, 20))
    lienzo.paste(Image.fromarray(gris).convert("RGB"), (0, 40))
    d = ImageDraw.Draw(lienzo)

    d.text((8, 4), titulo, fill=(255, 255, 255))
    for i, (nombre, (color, _)) in enumerate(ESTILO.items()):
        d.text((8 + 160 * i, 22), f"O {nombre}", fill=color)

    zonas: list[tuple[float, float]] = []
    for nombre, (estado, p) in marcas.items():
        if p is None:
            continue
        color, r = ESTILO[nombre]
        u, v = p[0] - x0, p[1] - y0 + 40
        caja = [u - r, v - r, u + r, v + r]
        if estado == "confirmado":
            d.ellipse(caja, outline=color, width=2)
        else:  # candidato sin confirmar: círculo discontinuo
            for a in range(0, 360, 40):
                d.arc(caja, a, a + 20, fill=color, width=2)
        if all(math.dist(p, q) > 8 for q in zonas):
            zonas.append(p)

    for i, p in enumerate(zonas[:3]):
        u, v = int(round(p[0])) - x0, int(round(p[1])) - y0
        parche = Image.fromarray(gris).crop((u - 25, v - 25, u + 25, v + 25)).resize((300, 300), Image.NEAREST)
        lienzo.paste(parche.convert("RGB"), (ancho + 10, 40 + i * 320))
        d.text((ancho + 14, 40 + i * 320 + 302), f"ampliacion ({p[0]:.0f}, {p[1]:.0f})", fill=(255, 255, 255))
    lienzo.save(destino)


def serie(tarea):
    carpeta, salida, calientes, k_haz = tarea
    nombre = f"{carpeta.parent.name}_{carpeta.name}"
    (salida / nombre).mkdir(parents=True, exist_ok=True)
    cfg = sat.Config()
    dets = {m: sat.DetectorSatelite(sat.Config(), calientes) for m in conv.METODOS}
    rois: deque = deque(maxlen=cfg.n_mediana)
    filas = []
    rutas = sat.elegir_serie(carpeta)
    cada = 10 if rutas[0].suffix.lower() == ".avi" else 1  # de los vídeos, 1 imagen de cada 10
    for i, (nombre_foto, img) in enumerate(sat.leer_fotogramas(rutas)):
        marcas, haz = {}, False
        for m, det in dets.items():
            conv.usar_metodo(m)
            r = det.procesar(img, nombre_foto)
            haz = haz or (m == "actual" and r.haz_visto)
            if r.x is None or not r.medida_nueva:
                marcas[m] = (r.estado, None)
            else:
                marcas[m] = ("confirmado" if r.estado == "siguiendo" else "candidato", (r.x, r.y))
        conv.usar_metodo("actual")
        roi, x0, y0 = sat.recortar_roi(img, cfg)
        rois.append(sat.corregir_calientes(roi, x0, y0, calientes))
        marcas["zonas"] = ("buscando", None)
        if len(rois) >= cfg.min_fotogramas:
            cs = rc.candidatos(sat.mediana_temporal(list(rois)), cfg, x0, y0, k_haz)
            cs = [c for c in cs if math.dist((c.x, c.y), cfg.centro_busqueda) <= cfg.radio_busqueda]
            if cs:
                c = min(cs, key=lambda c: math.dist((c.x, c.y), cfg.centro_busqueda))
                marcas["zonas"] = ("candidato", (c.x, c.y))
        if i % cada == 0:
            dibujar(img, marcas, f"{nombre}  fotograma {i}  haz={haz}", salida / nombre / f"f{i}.png")
        filas.append({"foto": nombre_foto, "haz": haz, "marcas": marcas})
    return nombre, filas


def texto(marca) -> str:
    estado, p = marca
    if p is None:
        return "-"
    return ("**" if estado == "confirmado" else "") + f"({p[0]:.0f}, {p[1]:.0f})" + ("**" if estado == "confirmado" else "?")


def informe(resultados, destino: Path, k_haz: float) -> None:
    algs = list(ESTILO)
    cab = "| Serie | " + " | ".join(algs) + " |\n|" + "---|" * (len(algs) + 1) + "\n"
    out = ["# RASA: series reales del 28/10 y 05/11\n",
           "Posiciones en píxeles del fotograma completo. **Negrita** = confirmado; con `?` = candidato sin "
           "confirmar; `-` = nada. **No hay posición verdadera**: una marca no es necesariamente un satélite.\n",
           "- `zonas` es la parte por zonas del algoritmo combinado, sin su confirmación independiente "
           f"(necesita 10 fotogramas y estas series tienen 5). Umbral del hessiano: {k_haz}.\n",
           "- Las series `STAR_*` son estrellas seguidas, no satélites.\n",
           "\n## Resumen (último fotograma)\n\n", cab]
    for nombre, filas in resultados:
        out.append(f"| {nombre} | " + " | ".join(texto(filas[-1]["marcas"][a]) for a in algs) + " |\n")
    out.append("\n## Cuántas series marca cada algoritmo (último fotograma)\n\n| Algoritmo | Series de satélite "
               "confirmadas | Series de estrella confirmadas |\n|---|---|---|\n")
    for a in algs[:-1]:
        conf = [n for n, f in resultados if f[-1]["marcas"][a][0] == "confirmado"]
        est = sum(n.startswith("STAR_") for n in conf)
        tot_est = sum(n.startswith("STAR_") for n, _ in resultados)
        out.append(f"| {a} | {len(conf) - est} de {len(resultados) - tot_est} | {est} de {tot_est} |\n")
    out.append("\n## Fotograma a fotograma\n")
    for nombre, filas in resultados:
        out.append(f"\n### {nombre}\n\nImágenes en `{nombre}/`.\n\n| Fotograma | haz visto | " + " | ".join(algs)
                   + " |\n|" + "---|" * (len(algs) + 2) + "\n")
        for i, f in enumerate(filas):
            out.append(f"| {i} | {'sí' if f['haz'] else 'no'} | " + " | ".join(texto(f["marcas"][a]) for a in algs) + " |\n")
    (destino / "reporte.md").write_text("".join(out), encoding="utf-8")


def main() -> None:
    ap = argparse.ArgumentParser(description="Algoritmos RASA sobre las series reales (prueba).")
    ap.add_argument("capobj", type=Path)
    ap.add_argument("--salida", type=Path, default=RAIZ / "out/rasaReal")
    ap.add_argument("--calientes", type=Path, default=AQUI / "calientes_rasa.json")
    ap.add_argument("--k-haz", type=float, default=7.0)
    args = ap.parse_args()
    calientes = []
    if args.calientes.exists():
        calientes = [tuple(p) for p in json.loads(args.calientes.read_text(encoding="utf-8"))]
    series = sorted(s for s in args.capobj.glob("*/*") if s.is_dir() and sat.listar_series(s))
    args.salida.mkdir(parents=True, exist_ok=True)
    with ProcessPoolExecutor(4) as ex:
        resultados = list(ex.map(serie, [(s, args.salida, calientes, args.k_haz) for s in series]))
    informe(resultados, args.salida, args.k_haz)
    print((args.salida / "reporte.md").read_text(encoding="utf-8").split("## Fotograma")[0])


if __name__ == "__main__":
    main()
