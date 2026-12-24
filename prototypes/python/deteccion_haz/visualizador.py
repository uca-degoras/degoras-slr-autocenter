"""
PRUEBA (prototipo en Python, no es código del producto) - issue 15.
Registro: docs/experimentos/2026-12-13_deteccion_de_haz.md

visualizador.py

Ventana interactiva para ver cómo cambia la detección del haz al mover los parámetros.
El tipo de cámara se decide automáticamente (AUTO): 585MC si la imagen tiene mosaico
con color, RASA si es monocroma.

Izquierda: la señal sobre la que se busca el haz (verde de verdad en la 585MC,
           imagen gris menos cielo en la RASA).
Derecha:   la imagen de fondo (color en la 585MC, gris en la RASA), con la punta
           detectada (verde) y el inicio detectado (rojo).

Nota: en la RASA solo afectan los deslizadores fraccion_circulo, sensibilidad_agrupacion
y minimo_adu_rasa. En la 585MC, todos menos minimo_adu_rasa.

Requisitos: numpy, pillow, matplotlib, scipy (los mismos que deteccion_haz.py)
Uso (desde prototypes/python/):
  python visualizador.py ../../pruebas/rasa/haz_fuerte/s102/0000.png
"""
import sys
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np
from matplotlib.widgets import Slider

from deteccion_haz import (
    PARAMETROS_DEFECTO,
    TipoCamara,
    cargar_imagen_gris,
    convertir_a_imagen_completa,
    convertir_mosaico_a_color,
    ejecutar_pipeline,
    reducir_2x2,
    resolver_tipo,
)


# ---------------------------------------------------------------------------
# VALORES INICIALES Y RANGOS DE LOS DESLIZADORES
# ---------------------------------------------------------------------------

# Parámetros de PARAMETROS_DEFECTO más el mínimo específico de la RASA (en ADU)
VALORES_INICIALES = dict(PARAMETROS_DEFECTO)


# Rango de cada deslizador: (mínimo, máximo)
RANGOS = {
    "umbral_verde": (0.0, 1.0),
    "umbral_ruido": (0.0, 50.0),
    "gamma": (0.05, 1.5),
    "minimo_adu": (0.0, 255.0),
    "minimo_adu_rasa": (0.0, 255.0),
    "fraccion_circulo": (0.0, 1.0),
    "sensibilidad_agrupacion": (0.0, 1.0),
}


# ---------------------------------------------------------------------------
# FUNCIONES AUXILIARES
# ---------------------------------------------------------------------------

def imagen_de_fondo(raw, tipo):
    """Devuelve (imagen, mapa_de_color) para el panel derecho.

    - MC585: el mosaico convertido a color (RGB).
    - RASA: la imagen gris reducida 2x2, es decir, la misma rejilla que usan las coordenadas.
    """
    if tipo is TipoCamara.RASA:
        return reducir_2x2(raw), "gray"
    return convertir_mosaico_a_color(raw), None


def ejecutar_visualizador(ruta_imagen):
    """Abre la ventana con dos paneles, el texto de estado y los deslizadores."""
    print("Parámetros iniciales:", VALORES_INICIALES)

    p = dict(VALORES_INICIALES)
    raw = cargar_imagen_gris(ruta_imagen, fraccion_circulo=p["fraccion_circulo"])
    tipo = resolver_tipo(raw, TipoCamara.AUTO, fraccion_circulo=p["fraccion_circulo"])
    print(f"Tipo de cámara detectado (AUTO): {tipo.value}")

    senal, punta, inicio = ejecutar_pipeline(raw, p, tipo=tipo)
    fondo, mapa = imagen_de_fondo(raw, tipo)

    # --- Disposición de la ventana ---
    fig = plt.figure(figsize=(14, 8))
    ax_senal = fig.add_axes([0.04, 0.30, 0.42, 0.62])
    ax_color = fig.add_axes([0.52, 0.30, 0.42, 0.62])
    fig.suptitle(Path(ruta_imagen).name)

    im_senal = ax_senal.imshow(senal, cmap="gray", vmin=0, vmax=255)
    ax_senal.axis("off")

    im_fondo = ax_color.imshow(fondo, cmap=mapa)
    punto_punta = ax_color.scatter([], [], c="lime", s=120, edgecolors="black", label="punta")
    punto_inicio = ax_color.scatter([], [], c="red", s=120, edgecolors="black", label="inicio")
    ax_color.legend(loc="upper right")
    ax_color.axis("off")

    def poner_titulos(tipo_actual):
        ax_senal.set_title(f"Señal del haz ({tipo_actual.value})")
        ax_color.set_title(f"Fondo ({tipo_actual.value}) con punta (verde) e inicio (rojo)")

    poner_titulos(tipo)
    texto_estado = fig.text(0.04, 0.265, "", fontsize=11, family="monospace")

    def pintar_puntos(punta_r, inicio_r):
        if punta_r is None:
            punto_punta.set_offsets(np.empty((0, 2)))
            punto_inicio.set_offsets(np.empty((0, 2)))
            return
        punto_punta.set_offsets([[punta_r.x, punta_r.y]])
        punto_inicio.set_offsets([[inicio_r.x, inicio_r.y]])

    def pintar_estado(tipo_actual, punta_r, inicio_r):
        if punta_r is None:
            texto_estado.set_text(f"[{tipo_actual.value}] Sin haz detectado")
            return
        completa = convertir_a_imagen_completa(punta_r, inicio_r)
        texto_estado.set_text(
            f"[{tipo_actual.value}]\n"
            f"Punta  (completa): x={completa['punta']['x']:.1f}  y={completa['punta']['y']:.1f}\n"
            f"Inicio (completa): x={completa['inicio']['x']:.1f}  y={completa['inicio']['y']:.1f}"
        )

    pintar_puntos(punta, inicio)
    pintar_estado(tipo, punta, inicio)

    # --- Deslizadores ---
    sliders = {}
    altura = 0.022
    y_inicio = 0.20
    for i, (nombre, (vmin, vmax)) in enumerate(RANGOS.items()):
        ax_slider = fig.add_axes([0.15, y_inicio - i * 0.026, 0.70, altura])
        sliders[nombre] = Slider(ax_slider, nombre, vmin, vmax,
                                 valinit=VALORES_INICIALES[nombre])

    # --- Actualización en tiempo real ---
    def al_cambiar(_):
        for nombre, slider in sliders.items():
            p[nombre] = slider.val

        raw_nueva = cargar_imagen_gris(ruta_imagen, fraccion_circulo=p["fraccion_circulo"])
        tipo_nuevo = resolver_tipo(raw_nueva, TipoCamara.AUTO,
                                   fraccion_circulo=p["fraccion_circulo"])
        nueva_senal, nueva_punta, nuevo_inicio = ejecutar_pipeline(raw_nueva, p, tipo=tipo_nuevo)
        nuevo_fondo, nuevo_mapa = imagen_de_fondo(raw_nueva, tipo_nuevo)

        im_senal.set_data(nueva_senal)
        im_fondo.set_data(nuevo_fondo)
        if nuevo_mapa is not None:
            im_fondo.set_cmap(nuevo_mapa)
        poner_titulos(tipo_nuevo)
        pintar_puntos(nueva_punta, nuevo_inicio)
        pintar_estado(tipo_nuevo, nueva_punta, nuevo_inicio)
        fig.canvas.draw_idle()

    for slider in sliders.values():
        slider.on_changed(al_cambiar)

    plt.show()


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("Uso: python visualizador.py RUTA_AL_PNG")
        raise SystemExit
    ejecutar_visualizador(sys.argv[1])