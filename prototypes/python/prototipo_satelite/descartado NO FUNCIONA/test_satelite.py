"""
PRUEBA (prototipo en Python, no es código del producto) - Issue #27 / Plan #14.
Registro: docs/experimentos/2026-12-22_deteccion_satelite.md

test_satelite.py

Evalúa deteccion_satelite.py sobre una secuencia (--dir) o sobre toda una
carpeta de secuencias (--suite, por ejemplo data/porculeras) comparando
contra ground_truth.json.

Uso (desde la raíz del repositorio):
  python prototypes/python/prototipo_satelite/test_satelite.py --dir data/porculeras/01_rasa_tenue_campo_denso_laser
  python prototypes/python/prototipo_satelite/test_satelite.py --suite data/porculeras --confirmar --suavizar-rasa
"""

from __future__ import annotations

import argparse
import math
from pathlib import Path

import numpy as np

from prototypes.python.prototipo_satelite.cacota.deteccion_satelite import (
    PARAMETROS_DEFECTO,
    ResultadoFrame,
    cargar_secuencia,
    coord_asociacion,
    ejecutar_pipeline_secuencia,
)


def _resumen_errores(errs_px: list[float], escala: float) -> dict[str, float | int]:
    if not errs_px:
        return {"n": 0}
    arr = np.asarray(errs_px, dtype=np.float64)
    return {
        "n": int(arr.size),
        "mean_px": float(arr.mean()),
        "median_px": float(np.median(arr)),
        "p95_px": float(np.percentile(arr, 95)),
        "rms_px": float(math.sqrt(float((arr * arr).mean()))),
        "max_px": float(arr.max()),
        "mean_arcsec": float(arr.mean() * escala),
        "median_arcsec": float(np.median(arr) * escala),
        "p95_arcsec": float(np.percentile(arr, 95) * escala),
        "rms_arcsec": float(math.sqrt(float((arr * arr).mean())) * escala),
        "max_arcsec": float(arr.max() * escala),
    }


def evaluar_contra_ground_truth(
    resultados: list[ResultadoFrame],
    ground_truth: dict,
    escala_arcsec_px: float,
) -> dict:
    """Calcula métricas de saturación, detección, clasificación y errores de centroide."""
    frames_gt = ground_truth.get("frames", [])
    mapa_gt_file = {f["file"]: f for f in frames_gt if "file" in f}
    fwhm_gt = float(ground_truth.get("fwhm_px", 2.0))
    radio_match = min(40.0, max(4.0, fwhm_gt))

    tecnicas = ("umbral", "cog", "win", "gauss2d")
    errores_todos: dict[str, list[float]] = {t: [] for t in tecnicas}
    errores_sat: dict[str, list[float]] = {t: [] for t in tecnicas}
    errores_est: dict[str, list[float]] = {t: [] for t in tecnicas}

    sat_global_diffs: list[int] = []
    sat_global_exactos = 0
    sat_local_cm = {"tp": 0, "tn": 0, "fp": 0, "fn": 0}
    det_cm = {"tp": 0, "fp": 0, "fn": 0}
    cls_sat_cm = {"tp": 0, "tn": 0, "fp": 0, "fn": 0}

    for res in resultados:
        f_gt = mapa_gt_file.get(res.archivo)
        if f_gt is None and res.indice < len(frames_gt):
            f_gt = frames_gt[res.indice]
        if f_gt is None:
            continue

        sat_gt = int(f_gt.get("saturated_pixels", 0))
        diff = abs(res.saturados_global - sat_gt)
        sat_global_diffs.append(diff)
        if diff == 0:
            sat_global_exactos += 1

        estrellas_gt = f_gt.get("stars", [])
        sat_gt_obj = f_gt.get("satellite")
        gt_objs: list[tuple[str, float, float, bool]] = [
            ("estrella", float(s["x"]), float(s["y"]), bool(s.get("saturated", False)))
            for s in estrellas_gt
        ]
        if sat_gt_obj is not None:
            gt_objs.append(("satelite", float(sat_gt_obj["x"]), float(sat_gt_obj["y"]), False))

        cands_val = [c for c in res.candidatos if not c.es_laser and c.clase != "laser"]

        parejas: list[tuple[float, int, int]] = []
        for ic, cand in enumerate(cands_val):
            cx, cy = coord_asociacion(cand)
            for ig, (_, gx, gy, _) in enumerate(gt_objs):
                d = math.hypot(cx - gx, cy - gy)
                if d <= radio_match:
                    parejas.append((d, ic, ig))
        parejas.sort(key=lambda t: t[0])

        usados_c: set[int] = set()
        usados_g: set[int] = set()
        cand_sat_pred = next((c for c in cands_val if c.clase == "satelite"), None)
        sat_acertado = False

        for _, ic, ig in parejas:
            if ic in usados_c or ig in usados_g:
                continue
            usados_c.add(ic)
            usados_g.add(ig)

            cand = cands_val[ic]
            tipo, gx, gy, sat_esperada = gt_objs[ig]

            for tec in tecnicas:
                if tec in cand.centroides_raw:
                    cx_t, cy_t = cand.centroides_raw[tec]
                    err = math.hypot(cx_t - gx, cy_t - gy)
                    errores_todos[tec].append(err)
                    if tipo == "satelite":
                        errores_sat[tec].append(err)
                    else:
                        errores_est[tec].append(err)

            if tipo == "estrella":
                if cand.saturated and sat_esperada:
                    sat_local_cm["tp"] += 1
                elif not cand.saturated and not sat_esperada:
                    sat_local_cm["tn"] += 1
                elif cand.saturated and not sat_esperada:
                    sat_local_cm["fp"] += 1
                else:
                    sat_local_cm["fn"] += 1
            elif tipo == "satelite" and cand is cand_sat_pred:
                sat_acertado = True

        det_cm["tp"] += len(usados_g)
        det_cm["fp"] += len(cands_val) - len(usados_c)
        det_cm["fn"] += len(gt_objs) - len(usados_g)

        if sat_gt_obj is not None:
            if sat_acertado:
                cls_sat_cm["tp"] += 1
            elif cand_sat_pred is not None:
                cls_sat_cm["fp"] += 1
                cls_sat_cm["fn"] += 1
            else:
                cls_sat_cm["fn"] += 1
        else:
            if cand_sat_pred is None:
                cls_sat_cm["tn"] += 1
            else:
                cls_sat_cm["fp"] += 1

    return {
        "frames_evaluados": len(sat_global_diffs),
        "radio_match_px": radio_match,
        "saturacion_global": {
            "exactos": sat_global_exactos,
            "total": len(sat_global_diffs),
            "mae_px": float(np.mean(sat_global_diffs)) if sat_global_diffs else 0.0,
            "max_diff_px": int(max(sat_global_diffs)) if sat_global_diffs else 0,
        },
        "saturacion_local": sat_local_cm,
        "deteccion": det_cm,
        "clasificacion_satelite": cls_sat_cm,
        "errores_todos": {t: _resumen_errores(errores_todos[t], escala_arcsec_px) for t in tecnicas},
        "errores_satelite": {t: _resumen_errores(errores_sat[t], escala_arcsec_px) for t in tecnicas},
        "errores_estrellas": {t: _resumen_errores(errores_est[t], escala_arcsec_px) for t in tecnicas},
    }


def imprimir_resumen_experimento(
    resultados: list[ResultadoFrame],
    metricas_gt: dict | None,
) -> None:
    """Imprime las tablas de métricas y tiempos de una secuencia."""
    if not resultados:
        print("Sin fotogramas procesados.")
        return

    n_frames = len(resultados)
    n_cands = sum(len(r.candidatos) for r in resultados)
    n_laser = sum(sum(1 for c in r.candidatos if c.es_laser or c.clase == "laser") for r in resultados)
    n_sat_cls = sum(sum(1 for c in r.candidatos if c.clase == "satelite") for r in resultados)
    sat_glob = [r.saturados_global for r in resultados]

    print(f"=== Resumen ({n_frames} fotogramas) ===")
    print(
        f"Candidatos totales: {n_cands} | marcados láser: {n_laser} | "
        f"frames con satélite clasificado: {n_sat_cls}/{n_frames}"
    )
    print(
        f"Saturación global (raw >= 255): min={min(sat_glob)}, "
        f"mediana={np.median(sat_glob):.1f}, max={max(sat_glob)}"
    )

    if metricas_gt is not None:
        sg = metricas_gt["saturacion_global"]
        sl = metricas_gt["saturacion_local"]
        det = metricas_gt["deteccion"]
        cls = metricas_gt["clasificacion_satelite"]

        print("\n--- Saturación (vs ground_truth.json) ---")
        print(
            f"Global: {sg['exactos']}/{sg['total']} exactos | "
            f"MAE={sg['mae_px']:.2f} px | max_diff={sg['max_diff_px']} px"
        )
        print(f"Local (estrellas): TP={sl['tp']} TN={sl['tn']} FP={sl['fp']} FN={sl['fn']}")

        print("\n--- Detección y clasificación (vs ground_truth.json) ---")
        print(f"Detección (radio={metricas_gt['radio_match_px']:.1f} px): TP={det['tp']} FP={det['fp']} FN={det['fn']}")
        print(f"Satélite: TP={cls['tp']} TN={cls['tn']} FP={cls['fp']} FN={cls['fn']}")

        for titulo, bloque in (
            ("Error de centroide — TODOS", metricas_gt["errores_todos"]),
            ("Error de centroide — SATÉLITE", metricas_gt["errores_satelite"]),
            ("Error de centroide — ESTRELLAS", metricas_gt["errores_estrellas"]),
        ):
            print(f"\n--- {titulo} ---")
            print("| Técnica | N | Media (px) | Mediana (px) | p95 (px) | RMS (px) | Máx (px) | Mediana (\") | p95 (\") |")
            print("| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |")
            for tec, s in bloque.items():
                if s["n"] == 0:
                    print(f"| {tec} | 0 | - | - | - | - | - | - | - |")
                else:
                    print(
                        f"| {tec} | {s['n']} | {s['mean_px']:.3f} | {s['median_px']:.3f} | "
                        f"{s['p95_px']:.3f} | {s['rms_px']:.3f} | {s['max_px']:.3f} | "
                        f"{s['median_arcsec']:.3f} | {s['p95_arcsec']:.3f} |"
                    )

    print("\n--- Coste por fotograma (ms) ---")
    claves = list(resultados[0].tiempos_ms.keys())
    print("| Etapa | Media (ms) | p95 (ms) |")
    print("| --- | ---: | ---: |")
    for clave in claves:
        vals = np.array([r.tiempos_ms.get(clave, 0.0) for r in resultados], dtype=np.float64)
        print(f"| {clave} | {vals.mean():.2f} | {np.percentile(vals, 95):.2f} |")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Test del pipeline de detección de satélite (Issue #27)")
    grupo = parser.add_mutually_exclusive_group(required=True)
    grupo.add_argument("--dir", type=Path, help="Carpeta de una secuencia PNG")
    grupo.add_argument("--suite", type=Path, help="Carpeta raíz con múltiples secuencias (ej. data/porculeras)")

    parser.add_argument("--camera", choices=["RASA", "585MC"], default=None)
    parser.add_argument("--metodo-fondo", choices=["global", "rejilla"], default=PARAMETROS_DEFECTO["metodo_fondo"])
    parser.add_argument("--metodo-deteccion", choices=["blobs", "detect_stars"], default=PARAMETROS_DEFECTO["metodo_deteccion"])
    parser.add_argument("--k", type=float, default=PARAMETROS_DEFECTO["k"])
    parser.add_argument("--min-pixels", type=int, default=PARAMETROS_DEFECTO["min_pixels"])
    parser.add_argument("--binning", type=int, default=PARAMETROS_DEFECTO["binning"])
    parser.add_argument("--suavizado", type=float, default=PARAMETROS_DEFECTO["suavizado"])
    parser.add_argument("--rcog", type=float, default=None)
    parser.add_argument("--escala", type=float, default=None)
    parser.add_argument("--confirmar", action="store_true")
    parser.add_argument("--suavizar-rasa", action="store_true")
    parser.add_argument("--laser-lineas", action="store_true")
    return parser.parse_args()


def _evaluar_una_carpeta(carpeta: Path, args: argparse.Namespace) -> None:
    rutas_png, gt = cargar_secuencia(carpeta)
    if not rutas_png:
        print(f"Aviso: no hay PNGs en {carpeta}")
        return

    camara = args.camera or (gt["camera"] if gt else "RASA")
    escala = (
        args.escala
        if args.escala is not None
        else (gt["scale_arcsec_px"] if gt else (1.9325 if camara == "RASA" else 0.0758))
    )
    resultados = ejecutar_pipeline_secuencia(
        rutas_png,
        camara=camara,
        metodo_fondo=args.metodo_fondo,
        metodo_deteccion=args.metodo_deteccion,
        k=args.k,
        min_pixels=args.min_pixels,
        binning=args.binning,
        suavizado=args.suavizado,
        rcog=args.rcog,
        escala=escala,
        confirmar=args.confirmar,
        suavizar_rasa=args.suavizar_rasa,
        laser_lineas=args.laser_lineas,
    )
    metricas_gt = evaluar_contra_ground_truth(resultados, gt, escala) if gt is not None else None
    imprimir_resumen_experimento(resultados, metricas_gt)


def main() -> None:
    args = parse_args()
    if args.dir is not None:
        _evaluar_una_carpeta(args.dir, args)
        return

    series = sorted(
        p for p in args.suite.rglob("*")
        if p.is_dir() and (p / "ground_truth.json").exists()
    )
    if not series:
        print(f"No se encontraron secuencias con ground_truth.json en {args.suite}")
        return

    for carpeta in series:
        print(f"\n##### {carpeta.name}")
        _evaluar_una_carpeta(carpeta, args)


if __name__ == "__main__":
    main()
