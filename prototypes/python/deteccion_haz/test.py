"""
PRUEBA (prototipo en Python, no es código del producto) - issue 15.
Registro: docs/experimentos/2026-12-13_deteccion_de_haz.md

test.py

Recorre las series de prueba de la 585MC y de la RASA y comprueba si el detector
acierta en cada fotograma. Incluye series con haz y series sin haz.

Criterios de cada fotograma:
  - Si ground_truth.json dice que hay haz, el detector debe encontrarlo y sus dos
    extremos deben estar cerca del haz real. Si no lo encuentra es un falso negativo.
  - Si no hay haz, el detector debe responder que no hay haz. Si responde que sí es
    un falso positivo.

Criterios según el estilo del haz:
  - 'cone' (RASA): criterio de issue 15 actualizado (ROA 16/12): acierta si la
    punta detectada está a TOLERANCIA_PX o menos de la punta real. La distancia
    del inicio y la cobertura se muestran como métrica informativa.
  - 'line' (585MC): el brillo es uniforme, así que los extremos se comparan sin orden.

Métricas que se imprimen por cámara:
  - Tasa de acierto general, de falsos positivos y de falsos negativos.
  - Tasa de detección sobre los fotogramas con haz.
  - Error de localización de la punta (px) y error angular (°): media, mediana y máximo.
  - Coste por fotograma (ms): media, mediana y máximo.

Uso (desde prototypes/python/):
  python test.py
"""
import json
import math
import time
from pathlib import Path

import matplotlib.pyplot as plt

'''from deteccion_haz import (
    PARAMETROS_DEFECTO,
    TipoCamara,
    cargar_imagen_gris,
    convertir_mosaico_a_color,
    detectar_haz_verde,
    reducir_2x2,
)'''

from deteccion_haz_greenExcess_dpot import (
    PARAMETROS_DEFECTO,
    TipoCamara,
    cargar_imagen_gris,
    convertir_mosaico_a_color,
    detectar_haz_verde,
    reducir_2x2,
)


# ---------------------------------------------------------------------------
# CONFIGURACIÓN
# ---------------------------------------------------------------------------

# Cada carpeta de pruebas se evalúa con el tipo de cámara que le corresponde
CARPETAS_PRUEBAS = {
    Path("pruebas_snr80/585mc"): TipoCamara.MC585,
    Path("pruebas_snr80/rasa"): TipoCamara.RASA,
}

# Distancia máxima, en píxeles de la imagen original, para considerar correcta una posición
TOLERANCIA_PX = 30.0

# Fracción mínima del haz real que debe cubrir la detección (0 a 1, informativo en RASA)
COBERTURA_MINIMA = 0.5

# Parámetros del detector: los mismos que usan el main y el visualizador
PARAMETROS = dict(PARAMETROS_DEFECTO)

# Si es True, se abre una ventana por cada fotograma con error
MOSTRAR_FALLOS = True


# ---------------------------------------------------------------------------
# GEOMETRÍA
# ---------------------------------------------------------------------------

def leer_verdad_de_serie(carpeta_serie):
    """Lee ground_truth.json y devuelve la lista de fotogramas de la serie."""
    ruta = carpeta_serie / "ground_truth.json"
    datos = json.loads(ruta.read_text(encoding="utf-8"))
    return datos["frames"]


def distancia(p, q):
    """Distancia euclídea entre p = {'x', 'y'} y q = (x, y)."""
    return math.hypot(p["x"] - q[0], p["y"] - q[1])


def distancia_a_segmento(p, a, b):
    """Distancia de p = {'x', 'y'} al segmento de a = (x, y) a b = (x, y).

    Devuelve (distancia, t). 't' es la posición de la proyección de p sobre el
    segmento: 0 en 'a', 1 en 'b'.
    """
    ax, ay = a
    bx, by = b
    dx, dy = bx - ax, by - ay
    longitud2 = dx * dx + dy * dy
    if longitud2 == 0:
        return math.hypot(p["x"] - ax, p["y"] - ay), 0.0

    t = ((p["x"] - ax) * dx + (p["y"] - ay) * dy) / longitud2
    t = min(max(t, 0.0), 1.0)
    cx, cy = ax + t * dx, ay + t * dy
    return math.hypot(p["x"] - cx, p["y"] - cy), t


def angulo_entre_rectas(p1, p2, q1, q2):
    """Ángulo en grados entre la recta p1-p2 y la recta q1-q2, sin tener en cuenta el sentido.

    El resultado va de 0 a 90. Devuelve None si alguno de los dos segmentos tiene longitud cero.
    """
    ux, uy = p2[0] - p1[0], p2[1] - p1[1]
    vx, vy = q2[0] - q1[0], q2[1] - q1[1]
    norma_u = math.hypot(ux, uy)
    norma_v = math.hypot(vx, vy)
    if norma_u == 0 or norma_v == 0:
        return None

    coseno = min(1.0, abs(ux * vx + uy * vy) / (norma_u * norma_v))
    return math.degrees(math.acos(coseno))


def medir_desviaciones(lb, punta_det, inicio_det):
    """Error de localización de la punta (px) y error angular (°) de un fotograma con haz.

    - 'cone': la punta detectada se compara con la punta real.
    - 'line': el brillo no distingue los extremos, así que se elige la asignación
      de menor error, igual que en comprobar_fotograma.

    El ángulo puede ser None si la detección tiene punta e inicio en el mismo píxel.
    """
    tip = (lb["tip_x"], lb["tip_y"])
    ini = (lb["x1"], lb["y1"])

    if lb.get("style") == "cone":
        error_punta = distancia(punta_det, tip)
    else:
        e_directo = max(distancia(punta_det, tip), distancia(inicio_det, ini))
        e_cruzado = max(distancia(punta_det, ini), distancia(inicio_det, tip))
        error_punta = distancia(punta_det, tip) if e_directo <= e_cruzado else distancia(punta_det, ini)

    angulo = angulo_entre_rectas(tip, ini, (punta_det["x"], punta_det["y"]),
                                 (inicio_det["x"], inicio_det["y"]))
    return error_punta, angulo


# ---------------------------------------------------------------------------
# CRITERIO DE ACIERTO
# ---------------------------------------------------------------------------

def comprobar_fotograma(ruta_png, verdad_frame, tipo):
    """Compara la detección de un fotograma con su verdad sintética.

    Devuelve (acierto, descripcion, punta_detectada, inicio_detectado).
    Las dos últimas son {'x', 'y'} en la imagen original, o None si no hay detección.
    Un fotograma sin haz con detección devuelve la detección igualmente, para
    poder contarlo como falso positivo.
    """
    lb = verdad_frame["laser_beam"]
    resultado = detectar_haz_verde(ruta_png, tipo=tipo, **PARAMETROS)
    hay_detectado = resultado is not False

    # Caso 1: no hay haz real
    if lb is None:
        if not hay_detectado:
            return True, "correcto: sin haz y sin detección", None, None
        punta_fp, inicio_fp = resultado
        return False, "falso positivo: detectó un haz donde no había", punta_fp, inicio_fp

    # Caso 2: hay haz real pero no se detecta
    if not hay_detectado:
        return False, "falso negativo: había haz y no se detectó", None, None

    # Caso 3: hay haz real y se detecta
    punta_det, inicio_det = resultado
    tip = (lb["tip_x"], lb["tip_y"])
    ini = (lb["x1"], lb["y1"])

    if lb.get("style") == "cone":
        error_punta = distancia(punta_det, tip)
        dist_inicio, cobertura = distancia_a_segmento(inicio_det, tip, ini)
        resumen = (f"punta a {error_punta:.1f} px, inicio a {dist_inicio:.1f} px del haz, "
                   f"cubre {cobertura * 100:.0f} % (info)")

        if error_punta > TOLERANCIA_PX:
            return False, f"fallo de posición de la punta: {resumen} (tolerancia {TOLERANCIA_PX} px)", punta_det, inicio_det
        return True, f"correcto: {resumen}", punta_det, inicio_det

    # Estilo 'line': los dos extremos se comparan sin orden
    dist_punta, t_punta = distancia_a_segmento(punta_det, tip, ini)
    dist_inicio, t_inicio = distancia_a_segmento(inicio_det, tip, ini)

    precision = max(dist_punta, dist_inicio)
    cobertura = max(t_punta, t_inicio) - min(t_punta, t_inicio)
    texto = f"a {precision:.1f} px del haz, cubre {cobertura * 100:.0f} %"

    if precision > TOLERANCIA_PX:
        return False, f"fallo de precisión: {texto} (tolerancia {TOLERANCIA_PX} px)", punta_det, inicio_det
    if cobertura < COBERTURA_MINIMA:
        return False, f"fallo de cobertura: {texto} (mínimo {COBERTURA_MINIMA * 100:.0f} %)", punta_det, inicio_det
    return True, f"correcto: {texto}", punta_det, inicio_det


# ---------------------------------------------------------------------------
# ACUMULACIÓN DE MÉTRICAS
# ---------------------------------------------------------------------------

def nuevo_acumulador():
    """Contadores y listas de medidas de una cámara. Todos empiezan vacíos."""
    return {
        "total": 0,
        "aciertos": 0,
        "con_haz": 0,
        "sin_haz": 0,
        "falsos_positivos": 0,
        "falsos_negativos": 0,
        "con_deteccion": 0,
        "punta_en_tolerancia": 0,
        "errores_punta": [],
        "angulos": [],
        "ms": [],
    }


def registrar(acc, verdad_frame, acierto, punta_det, inicio_det, ms):
    """Añade un fotograma al acumulador de su cámara."""
    lb = verdad_frame["laser_beam"]
    acc["total"] += 1
    acc["ms"].append(ms)
    if acierto:
        acc["aciertos"] += 1

    if lb is None:
        acc["sin_haz"] += 1
        if punta_det is not None:
            acc["falsos_positivos"] += 1
        return

    acc["con_haz"] += 1
    if punta_det is None:
        acc["falsos_negativos"] += 1
        return

    acc["con_deteccion"] += 1
    error_punta, angulo = medir_desviaciones(lb, punta_det, inicio_det)
    acc["errores_punta"].append(error_punta)
    if error_punta <= TOLERANCIA_PX:
        acc["punta_en_tolerancia"] += 1
    if angulo is not None:
        acc["angulos"].append(angulo)


def porcentaje(numerador, denominador):
    """Texto con el porcentaje, o '–' si no hay denominador."""
    if denominador == 0:
        return "–"
    return f"{100 * numerador / denominador:.1f} %"


def resumen_de(valores, decimales=2):
    """Texto 'media | mediana | máximo' de una lista, o 'sin datos' si está vacía."""
    if not valores:
        return "sin datos"
    media = sum(valores) / len(valores)
    ordenados = sorted(valores)
    mitad = len(ordenados) // 2
    mediana = ordenados[mitad] if len(ordenados) % 2 else (ordenados[mitad - 1] + ordenados[mitad]) / 2
    return (f"media {media:.{decimales}f} | mediana {mediana:.{decimales}f} | "
            f"máximo {max(valores):.{decimales}f} (n={len(valores)})")


def imprimir_resumen(titulo, acc):
    """Imprime las métricas de una cámara."""
    print(f"\n{titulo}")
    print(f"  Fotogramas: {acc['total']} (con haz: {acc['con_haz']}, sin haz: {acc['sin_haz']})")
    print(f"  Tasa de acierto general: {acc['aciertos']}/{acc['total']} "
          f"({porcentaje(acc['aciertos'], acc['total'])})")
    print(f"  Tasa de falsos positivos: {acc['falsos_positivos']}/{acc['sin_haz']} "
          f"({porcentaje(acc['falsos_positivos'], acc['sin_haz'])})")
    print(f"  Tasa de falsos negativos: {acc['falsos_negativos']}/{acc['con_haz']} "
          f"({porcentaje(acc['falsos_negativos'], acc['con_haz'])})")
    print(f"  Tasa de detección (con haz): {acc['con_deteccion']}/{acc['con_haz']} "
          f"({porcentaje(acc['con_deteccion'], acc['con_haz'])})")
    print(f"  Punta dentro de tolerancia (<= {TOLERANCIA_PX:.0f} px): "
          f"{acc['punta_en_tolerancia']}/{acc['con_haz']} "
          f"({porcentaje(acc['punta_en_tolerancia'], acc['con_haz'])})")
    print(f"  Error de localización de la punta (px): {resumen_de(acc['errores_punta'])}")
    print(f"  Error angular (°): {resumen_de(acc['angulos'])}")
    print(f"  Coste por fotograma (ms): {resumen_de(acc['ms'], decimales=1)}")


# ---------------------------------------------------------------------------
# VISUALIZACIÓN DE FALLOS
# ---------------------------------------------------------------------------

def mostrar_fallo(ruta_png, verdad_frame, punta_detectada, inicio_detectado, tipo, titulo):
    """Muestra el fotograma con el haz real y los extremos detectados.

    - Línea verde discontinua: haz real (de la punta real a su extremo).
    - Punta detectada: verde. Inicio detectado: rojo.

    Las coordenadas están en la imagen ORIGINAL. Para pintarlas sobre la imagen
    reducida que se muestra hay que dividir entre 2 y restar 0.5.
    La RASA se muestra en gris (reducida); la 585MC en color.
    """
    raw = cargar_imagen_gris(ruta_png, fraccion_circulo=PARAMETROS["fraccion_circulo"])
    plt.figure(figsize=(9, 7))
    if tipo is TipoCamara.RASA:
        plt.imshow(reducir_2x2(raw), cmap="gray")
    else:
        plt.imshow(convertir_mosaico_a_color(raw))

    lb = verdad_frame["laser_beam"]
    if lb is not None:
        xa, ya = (lb["tip_x"] - 0.5) / 2, (lb["tip_y"] - 0.5) / 2
        xb, yb = (lb["x1"] - 0.5) / 2, (lb["y1"] - 0.5) / 2
        plt.plot([xa, xb], [ya, yb], "g--", linewidth=2, label="haz REAL")

    if punta_detectada is not None:
        xp = (punta_detectada["x"] - 0.5) / 2
        yp = (punta_detectada["y"] - 0.5) / 2
        plt.scatter(xp, yp, c="lime", s=120, edgecolors="black",
                    label=f"punta DETECTADA ({punta_detectada['x']:.0f}, {punta_detectada['y']:.0f})")

    if inicio_detectado is not None:
        xi = (inicio_detectado["x"] - 0.5) / 2
        yi = (inicio_detectado["y"] - 0.5) / 2
        plt.scatter(xi, yi, c="red", s=120, edgecolors="black",
                    label=f"inicio DETECTADO ({inicio_detectado['x']:.0f}, {inicio_detectado['y']:.0f})")

    plt.legend(loc="upper right")
    plt.title(titulo)
    plt.axis("off")
    plt.show()


# ---------------------------------------------------------------------------
# PROGRAMA PRINCIPAL
# ---------------------------------------------------------------------------

if __name__ == "__main__":
    # Reunir todas las series de todas las carpetas, con el tipo de cámara de cada una
    series = []
    for base, tipo in CARPETAS_PRUEBAS.items():
        if not base.exists():
            print(f"Aviso: no existe la carpeta {base.resolve()}")
            continue
        for carpeta in sorted(p for p in base.rglob("*")
                              if p.is_dir() and (p / "ground_truth.json").exists()):
            series.append((base, tipo, carpeta))

    if not series:
        print("No se encontraron series en ninguna carpeta de pruebas.")
        raise SystemExit

    print("Parámetros:", PARAMETROS)

    acumuladores = {TipoCamara.MC585: nuevo_acumulador(), TipoCamara.RASA: nuevo_acumulador()}
    fallos = []

    for base, tipo, carpeta in series:
        frames = leer_verdad_de_serie(carpeta)
        etiqueta = f"{base.name}/{carpeta.relative_to(base)}"
        print(f"\nSerie: {etiqueta} [{tipo.value}]")

        for verdad_frame in frames:
            ruta_png = carpeta / verdad_frame["file"]

            # Coste: incluye cargar el PNG, ejecutar el detector y comparar con la verdad
            t0 = time.perf_counter()
            acierto, descripcion, punta_det, inicio_det = comprobar_fotograma(
                ruta_png, verdad_frame, tipo)
            ms = (time.perf_counter() - t0) * 1000.0

            registrar(acumuladores[tipo], verdad_frame, acierto, punta_det, inicio_det, ms)

            if not acierto:
                nombre = f"{etiqueta}/{verdad_frame['file']}"
                fallos.append((nombre, descripcion, ruta_png, verdad_frame,
                               punta_det, inicio_det, tipo))

            print(f"  {verdad_frame['file']}: {descripcion} [{ms:.1f} ms]")

    # Resumen general
    total = sum(a["total"] for a in acumuladores.values())
    aciertos = sum(a["aciertos"] for a in acumuladores.values())
    print("\n" + "=" * 60)
    print(f"Aciertos totales: {aciertos}/{total} ({porcentaje(aciertos, total)})")

    # Resumen por cámara
    print("\n" + "=" * 60)
    print("RESUMEN POR CÁMARA")
    imprimir_resumen("1- CAMARA 585MC", acumuladores[TipoCamara.MC585])
    imprimir_resumen("2- RASA", acumuladores[TipoCamara.RASA])

    # Lista de errores
    print("\n" + "=" * 60)
    if fallos:
        print("Imágenes con error:")
        for nombre, descripcion, *_ in fallos:
            print(f"  - {nombre}: {descripcion}")
    else:
        print("Ninguna imagen con error.")

    if fallos and MOSTRAR_FALLOS:
        print("\nAbriendo la imagen de cada fallo. Cierra la ventana para pasar a la siguiente.")
        for nombre, descripcion, ruta_png, verdad_frame, punta_det, inicio_det, tipo in fallos:
            mostrar_fallo(ruta_png, verdad_frame, punta_det, inicio_det, tipo,
                          titulo=f"{nombre}\n{descripcion}")