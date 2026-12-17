"""
PRUEBA (prototipo en Python, no es código del producto) - issue 15.
Registro: docs/experimentos/2026-12-13_deteccion_de_haz.md

deteccion_haz_greenExcess_dpot.py

Variante de deteccion_haz.py. La única diferencia está en el paso 1 de la 585MC:
en lugar del exceso de verde propio, se usa una reimplementación del mapa greenExcess
de dpot (green_excess.h). Lo demás (RASA, pasos 2 a 6, coordenadas) es idéntico.

Pasos del mapa greenExcess:
  1. Separar el mosaico en planos R, G y B.
  2. k = mediana(G) / mediana((R + B) / 2), dentro del diafragma.
  3. Mapa = G - k * (R + B) / 2. En blanco da ~0; en el haz, positivo.
  4. Fuera del diafragma (y la estrella principal, si se indica) se rellena con la mediana del campo.
  5. Se resta una media 61x61 (quita el fondo) y se suaviza 15x15 (quita ruido).

Limitación: el paso 4 no tapa la estrella principal en el detector, porque el detector
no conoce su posición. Se puede pasar como parámetro de mapa_green_excess.

Requisitos: numpy, pillow, matplotlib, scipy
"""
from collections import namedtuple
from enum import Enum
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np
from PIL import Image
from scipy import ndimage


class TipoCamara(Enum):
    """Tipo de cámara que produjo la imagen. Decide cómo se obtiene la señal del haz.

    RASA:  monocroma. La señal es la imagen gris menos el cielo.
    MC585: mosaico RGGB con color. La señal es el mapa greenExcess.
    AUTO:  se decide mirando la propia imagen (ver detectar_tipo_camara).
    """
    RASA = "RASA"
    MC585 = "585MC"
    AUTO = "AUTO"


# Un píxel de una agrupación: intensidad relativa (0 a 1) y coordenadas en la
# rejilla reducida 2x2 (ver reducir_2x2 y convertir_a_imagen_completa).
Pixel = namedtuple("Pixel", ["intensidad", "x", "y"])


# Valores por defecto de todos los parámetros. test.py, visualizador.py y el
# programa principal los leen de aquí.
PARAMETROS_DEFECTO = {
    "umbral_verde": 0.35,            # 585MC: no se usa en esta variante (greenExcess no tiene umbral relativo)
    "umbral_ruido": 11.5,            # 585MC: ADU que se restan antes del realce
    "gamma": 0.20,                   # 585MC: potencia del realce (menor = sube más los débiles)
    "minimo_adu": 60.0,              # 585MC: intensidad mínima (escala 0 a 255)
    "minimo_adu_rasa": 10.0,         # RASA: intensidad mínima en ADU sobre el cielo
    "fraccion_circulo": 0.85,        # radio del círculo de la lente (0 = sin círculo, 1 = máximo)
    "sensibilidad_agrupacion": 0.88, # cuántos píxeles entran en la agrupación del haz (0 a 1)
}


# ===========================================================================
# CARGA Y UTILIDADES
# ===========================================================================

def mascara_circular(alto, ancho, fraccion=1.0):
    """Máscara booleana que vale True dentro del círculo de la lente.

    El centro del círculo es el centro de la imagen. El radio es 'fraccion' veces
    el radio máximo (la mitad del lado menor). Con fraccion = 0 no se enmascara nada.
    """
    fraccion = min(max(fraccion, 0.0), 1.0)
    if fraccion == 0.0:
        return np.ones((alto, ancho), dtype=bool)

    cy = (alto - 1) / 2.0
    cx = (ancho - 1) / 2.0
    radio = fraccion * min(alto, ancho) / 2.0

    yy, xx = np.mgrid[0:alto, 0:ancho]
    return (xx - cx) ** 2 + (yy - cy) ** 2 <= radio ** 2


def cargar_imagen_gris(ruta, fraccion_circulo=1.0):
    """Lee un PNG como matriz de valores (0 a 255) y pone a cero lo que queda fuera del círculo."""
    imagen = np.asarray(Image.open(ruta).convert("L"), dtype=np.float32)
    imagen[~mascara_circular(*imagen.shape, fraccion=fraccion_circulo)] = 0.0
    return imagen


def mostrar_en_gris(imagen, titulo="imagen"):
    """Abre una ventana con la matriz en escala de grises (0 negro, valor máximo blanco)."""
    plt.figure(figsize=(8, 6))
    plt.imshow(imagen, cmap="gray")
    plt.title(titulo)
    plt.colorbar(label="ADU")
    plt.show()


def convertir_mosaico_a_color(raw):
    """Convierte un mosaico RGGB en una imagen RGB de la mitad de tamaño.

    Cada bloque 2x2 aporta un rojo, dos verdes (se promedian) y un azul.
    Solo reorganiza los datos que ya hay; no interpola nada.
    """
    rojo = raw[0::2, 0::2]
    verde = (raw[0::2, 1::2] + raw[1::2, 0::2]) / 2.0
    azul = raw[1::2, 1::2]

    color = np.dstack([rojo, verde, azul])
    return np.clip(color / 255.0, 0.0, 1.0)


# ===========================================================================
# PASO 1 (585MC): MAPA GREENEXCESS Y REALCE
# ===========================================================================

def separar_planos_rggb(raw):
    """Separa el mosaico RGGB en tres planos R, G y B de la mitad de tamaño.

    G es la media de los dos verdes de cada bloque 2x2.
    """
    rojo = raw[0::2, 0::2]
    verde = (raw[0::2, 1::2] + raw[1::2, 0::2]) / 2.0
    azul = raw[1::2, 1::2]
    return rojo, verde, azul


def mapa_green_excess(raw, fraccion_circulo=1.0, estrella_reducida=None):
    """Mapa de exceso de verde según el greenExcess de dpot (reimplementación en Python).

    Pasos:
      1. Separar los planos R, G y B (separar_planos_rggb).
      2. k = mediana(G) / mediana((R + B) / 2), dentro del diafragma. Iguala el blanco del cielo.
      3. Mapa = G - k * (R + B) / 2. En blanco da ~0; en el haz, positivo.
      4. Fuera del diafragma, y dentro de la estrella principal si se indica, se pone la
         mediana del campo.
      5. Se resta una media 61x61 (quita el fondo) y se suaviza 15x15 (quita ruido).

    estrella_reducida: (x, y, radio) de la estrella principal, en la rejilla reducida,
                       o None. El detector no la conoce, así que por defecto es None.

    Devuelve (mapa, k). El mapa tiene la mitad de tamaño que la imagen original.
    """
    rojo, verde, azul = separar_planos_rggb(raw)
    dentro = mascara_circular(*verde.shape, fraccion=fraccion_circulo)

    referencia = (rojo + azul) / 2.0
    k = np.median(verde[dentro]) / max(np.median(referencia[dentro]), 1e-9)

    mapa = verde - k * referencia
    mediana_campo = np.median(mapa[dentro])
    mapa = np.where(dentro, mapa, mediana_campo)

    if estrella_reducida is not None:
        ex, ey, radio = estrella_reducida
        yy, xx = np.mgrid[0:mapa.shape[0], 0:mapa.shape[1]]
        mapa[(xx - ex) ** 2 + (yy - ey) ** 2 <= radio ** 2] = mediana_campo

    mapa = mapa - ndimage.uniform_filter(mapa, size=61, mode="reflect")
    mapa = ndimage.uniform_filter(mapa, size=15, mode="reflect")
    return mapa, k


def calcular_verde_de_mas(raw, umbral=0.10, fraccion_circulo=1.0):
    """Exceso de verde propio (variante anterior, sin usar en esta variante).

    Se conserva para poder comparar con el método original. Compara G con la
    referencia (R + B) / 2 y conserva el exceso que supera 'umbral' en proporción.
    """
    rojo, verde, azul = separar_planos_rggb(raw)
    dentro = mascara_circular(*rojo.shape, fraccion=fraccion_circulo)

    referencia = (rojo + azul) / 2.0
    factor_cielo = np.median(verde[dentro]) / max(np.median(referencia[dentro]), 1e-9)

    referencia_ajustada = np.maximum(factor_cielo * referencia, 1e-9)
    exceso = verde - referencia_ajustada
    exceso_relativo = exceso / referencia_ajustada

    resultado = np.where(exceso_relativo > umbral, exceso, 0.0)
    resultado[~dentro] = 0.0
    return resultado


def realzar_verde(exceso, umbral_ruido=0.0, percentil=99.5, gamma=0.5):
    """Estira el verde que queda tras el umbral para que los haces débiles no desaparezcan.

    1. Resta umbral_ruido y pone a cero lo que quede por debajo.
    2. Divide entre el percentil indicado (el haz más fuerte queda cerca de 1).
    3. Aplica gamma: con valores menores que 1 los valores bajos suben mucho.
    4. Devuelve valores entre 0 y 255.

    El percentil 99.5 evita que un píxel aislado de ruido fije la escala.
    """
    util = np.clip(exceso - umbral_ruido, 0.0, None)
    referencia = np.percentile(util, percentil)
    if referencia <= 0:
        return np.zeros_like(util)

    normalizada = np.clip(util / referencia, 0.0, 1.0)
    return (normalizada ** gamma) * 255.0


# ===========================================================================
# PASO 2: ¿HAY HAZ?
# ===========================================================================

def no_hay_haz(senal, minimo_adu=10.0, sigma=2.0):
    """True si no hay haz: el máximo de la señal suavizada no llega a minimo_adu.

    El suavizado hace que un haz continuo se mantenga y que los píxeles
    aislados de ruido se apaguen.
    """
    suavizada = ndimage.gaussian_filter(senal, sigma=sigma)
    return suavizada.max() < minimo_adu


# ===========================================================================
# PASO 3: LA AGRUPACIÓN MÁS GRANDE
# ===========================================================================

def encontrar_mancha_mas_grande(senal, sensibilidad_agrupacion=0.5, sigma=2.0):
    """Devuelve los píxeles de la agrupación conectada más grande, como lista de Pixel.

    sensibilidad_agrupacion decide qué fracción del máximo hace falta para entrar:
      fraccion = 0.95 - 0.9 * sensibilidad
      (0 -> 95 % del máximo; 0.5 -> 50 %; 1 -> 5 %)

    Pasos internos: suavizar, umbralizar, agrupar píxeles conectados (8 vecinos)
    y quedarse con la agrupación de más píxeles. La intensidad de cada Pixel es
    su valor suavizado dividido entre el máximo.
    """
    sensibilidad = min(max(sensibilidad_agrupacion, 0.0), 1.0)
    fraccion = 0.95 - 0.9 * sensibilidad

    suavizada = ndimage.gaussian_filter(senal, sigma=sigma)
    maximo = suavizada.max()

    mascara = suavizada >= fraccion * maximo
    etiquetas, _ = ndimage.label(mascara, structure=np.ones((3, 3), dtype=int))

    tamanos = np.bincount(etiquetas.ravel())[1:]     # la etiqueta 0 es el fondo
    agrupacion_elegida = int(np.argmax(tamanos)) + 1

    ys, xs = np.nonzero(etiquetas == agrupacion_elegida)
    return [Pixel(float(suavizada[y, x] / maximo), int(x), int(y)) for y, x in zip(ys, xs)]


# ===========================================================================
# PASO 4: LOS DOS EXTREMOS
# ===========================================================================

def encontrar_extremos_de_mancha(pixeles):
    """Devuelve los dos píxeles de la agrupación más alejados entre sí.

    Dos pasadas: desde un píxel cualquiera se busca el más lejano (A); desde A,
    el más lejano (B). Para formas alargadas, como un haz, A y B son los extremos.
    """
    coordenadas = np.array([(p.x, p.y) for p in pixeles], dtype=float)

    def indice_mas_lejano(origen):
        distancias_al_cuadrado = np.sum((coordenadas - origen) ** 2, axis=1)
        return int(np.argmax(distancias_al_cuadrado))

    a = indice_mas_lejano(coordenadas[0])
    b = indice_mas_lejano(coordenadas[a])
    return pixeles[a], pixeles[b]


# ===========================================================================
# PASO 5: CUÁL ES LA PUNTA
# ===========================================================================

def brillo_entorno(senal, x, y, radio=3):
    """Brillo medio de un cuadrado de (2·radio + 1) píxeles centrado en (x, y)."""
    y0, y1 = max(0, y - radio), min(senal.shape[0], y + radio + 1)
    x0, x1 = max(0, x - radio), min(senal.shape[1], x + radio + 1)
    return float(senal[y0:y1, x0:x1].mean())


def separar_punta_e_inicio(extremos, senal, radio=3):
    """Devuelve (punta, inicio). La punta es el extremo con más brillo alrededor.

    Se compara el brillo medio del entorno y no el de un solo píxel, para que
    el ruido de un píxel no decida. Trabaja en coordenadas reducidas.
    """
    a, b = extremos
    brillo_a = brillo_entorno(senal, a.x, a.y, radio)
    brillo_b = brillo_entorno(senal, b.x, b.y, radio)
    if brillo_a >= brillo_b:
        return a, b
    return b, a


# ===========================================================================
# PASO 6: COORDENADAS EN LA IMAGEN ORIGINAL
# ===========================================================================

def convertir_a_imagen_completa(punta, inicio):
    """Pasa las coordenadas de la rejilla reducida a la imagen original.

    Un píxel reducido (x, y) es el bloque 2x2 que empieza en (2x, 2y). Su centro
    está en (2x + 0.5, 2y + 0.5). Devuelve {'punta': {'x','y'}, 'inicio': {'x','y'}}.
    """
    def a_completa(p):
        return {"x": 2 * p.x + 0.5, "y": 2 * p.y + 0.5}

    return {"punta": a_completa(punta), "inicio": a_completa(inicio)}


# ===========================================================================
# DIBUJADO (solo para revisar visualmente)
# ===========================================================================

def dibujar_haz_sobre_color(raw, punta_reducida, inicio_reducido):
    """Muestra el mosaico en color (585MC) con la punta en verde y el inicio en rojo.

    Recibe las coordenadas de la rejilla reducida, las mismas de los pasos 3 a 5.
    """
    color = convertir_mosaico_a_color(raw)

    plt.figure(figsize=(8, 6))
    plt.imshow(color)
    plt.scatter(punta_reducida.x, punta_reducida.y, c="green", s=80,
                edgecolors="white", label="punta (más brillante)")
    plt.scatter(inicio_reducido.x, inicio_reducido.y, c="red", s=80,
                edgecolors="white", label="inicio")
    plt.legend()
    plt.title("Haz detectado (585MC)")
    plt.axis("off")
    plt.show()


def dibujar_haz_sobre_gris(imagen_reducida, punta_reducida, inicio_reducido):
    """Muestra la señal gris (RASA) con la punta en verde y el inicio en rojo.

    No usa convertir_mosaico_a_color: la imagen ya tiene la rejilla reducida,
    así que las coordenadas coinciden con los píxeles.
    """
    plt.figure(figsize=(8, 6))
    plt.imshow(imagen_reducida, cmap="gray")
    plt.scatter(punta_reducida.x, punta_reducida.y, c="lime", s=80,
                edgecolors="black", label="punta (más brillante)")
    plt.scatter(inicio_reducido.x, inicio_reducido.y, c="red", s=80,
                edgecolors="black", label="inicio")
    plt.legend()
    plt.title("Haz detectado (RASA)")
    plt.axis("off")
    plt.show()


# ===========================================================================
# TIPO DE CÁMARA Y SEÑAL DE LA RASA
# ===========================================================================

def detectar_tipo_camara(raw, fraccion_circulo=1.0, umbral_color=0.05):
    """Decide si la imagen es un mosaico con color (585MC) o monocroma (RASA).

    En un mosaico RGGB las cuatro posiciones de cada bloque 2x2 tienen niveles
    distintos (el cielo tiene tono). En una imagen monocroma, los cuatro niveles
    son iguales. Se toma la mediana de cada posición dentro del círculo y se mide
    su separación relativa: (máximo - mínimo) / media. Las medianas evitan que las
    estrellas alteren el resultado.
    """
    dentro = mascara_circular(*raw.shape, fraccion=fraccion_circulo)

    medianas = []
    for fila, col in [(0, 0), (0, 1), (1, 0), (1, 1)]:
        muestra = raw[fila::2, col::2][dentro[fila::2, col::2]]
        medianas.append(float(np.median(muestra)) if muestra.size else 0.0)

    media = float(np.mean(medianas))
    if media <= 0:
        return TipoCamara.RASA

    separacion = (max(medianas) - min(medianas)) / media
    return TipoCamara.MC585 if separacion > umbral_color else TipoCamara.RASA


def reducir_2x2(raw):
    """Promedia cada bloque 2x2 y devuelve la rejilla reducida, la del mosaico 585MC.

    Si el alto o el ancho son impares, la última fila o columna se descarta.
    """
    alto, ancho = raw.shape
    alto_par, ancho_par = (alto // 2) * 2, (ancho // 2) * 2
    return (raw[:alto_par, :ancho_par]
            .reshape(alto_par // 2, 2, ancho_par // 2, 2)
            .mean(axis=(1, 3)))


def cielo_rasa(raw, fraccion_circulo=1.0):
    """Nivel del cielo de una RASA: mediana de la rejilla reducida dentro del círculo."""
    bloques = reducir_2x2(raw)
    dentro = mascara_circular(*bloques.shape, fraccion=fraccion_circulo)
    return float(np.median(bloques[dentro])) if np.any(dentro) else 0.0


def senal_rasa(raw, fraccion_circulo=1.0):
    """Señal del haz en una RASA: la imagen reducida menos el cielo, sin valores negativos.

    No hay verde que calcular ni realce que aplicar. Fuera del círculo, cero.
    """
    bloques = reducir_2x2(raw)
    dentro = mascara_circular(*bloques.shape, fraccion=fraccion_circulo)
    senal = np.clip(bloques - cielo_rasa(raw, fraccion_circulo), 0.0, None)
    senal[~dentro] = 0.0
    return senal


def resolver_tipo(raw, tipo, fraccion_circulo=1.0):
    """Devuelve RASA o MC585. Si tipo es AUTO, lo decide detectar_tipo_camara.

    Acepta el enum o su texto ("RASA", "585MC", "AUTO").
    """
    tipo = TipoCamara(tipo)
    if tipo is TipoCamara.AUTO:
        return detectar_tipo_camara(raw, fraccion_circulo=fraccion_circulo)
    return tipo


# ===========================================================================
# ORQUESTACIÓN
# ===========================================================================

def ejecutar_pipeline(raw, parametros, tipo=TipoCamara.AUTO):
    """Ejecuta los pasos 1 a 5 sobre una imagen ya cargada.

    Paso 1 según el tipo:
      - MC585: mapa greenExcess, realce y comprobación con minimo_adu.
      - RASA:  imagen gris menos cielo, sin realce, y comprobación con minimo_adu_rasa.

    Devuelve (senal, punta, inicio) con punta e inicio en la rejilla reducida.
    Si no hay haz, devuelve (senal, None, None).
    """
    tipo = resolver_tipo(raw, tipo, fraccion_circulo=parametros["fraccion_circulo"])

    if tipo is TipoCamara.RASA:
        senal = senal_rasa(raw, fraccion_circulo=parametros["fraccion_circulo"])
        minimo = parametros["minimo_adu_rasa"]
    else:
        mapa, _ = mapa_green_excess(raw, fraccion_circulo=parametros["fraccion_circulo"])
        senal = realzar_verde(mapa, umbral_ruido=parametros["umbral_ruido"],
                              gamma=parametros["gamma"])
        minimo = parametros["minimo_adu"]

    if no_hay_haz(senal, minimo_adu=minimo):
        return senal, None, None

    pixeles = encontrar_mancha_mas_grande(
        senal, sensibilidad_agrupacion=parametros["sensibilidad_agrupacion"])
    extremos = encontrar_extremos_de_mancha(pixeles)
    punta, inicio = separar_punta_e_inicio(extremos, senal)
    return senal, punta, inicio


def detectar_haz_verde(ruta_imagen, tipo=TipoCamara.AUTO, **parametros):
    """Detecta el haz en un PNG y devuelve sus extremos en la imagen original.

    Devuelve (punta, inicio), cada uno como {'x': ..., 'y': ...} en píxeles de la
    imagen original, o False si no hay haz.

    tipo: TipoCamara.RASA, TipoCamara.MC585 o TipoCamara.AUTO (por defecto).
          También acepta "RASA", "585MC" o "AUTO".
    Los parámetros que no se pasen toman el valor de PARAMETROS_DEFECTO.
    """
    p = {**PARAMETROS_DEFECTO, **parametros}
    raw = cargar_imagen_gris(ruta_imagen, fraccion_circulo=p["fraccion_circulo"])
    _, punta, inicio = ejecutar_pipeline(raw, p, tipo=tipo)
    if punta is None:
        return False
    completa = convertir_a_imagen_completa(punta, inicio)
    return completa["punta"], completa["inicio"]


# ===========================================================================
# PROGRAMA PRINCIPAL (recorrido paso a paso con gráficas)
# ===========================================================================

if __name__ == "__main__":
    ruta = Path("./pruebas/snr45/585mc/haz_base/s2/0000.png")
    parametros = dict(PARAMETROS_DEFECTO)
    tipo_pedido = TipoCamara.AUTO

    imagen = cargar_imagen_gris(ruta, fraccion_circulo=parametros["fraccion_circulo"])
    print(f"Tamaño {imagen.shape} | min {imagen.min():.0f} | max {imagen.max():.0f}")

    # Paso 0: tipo de cámara
    tipo = resolver_tipo(imagen, tipo_pedido, fraccion_circulo=parametros["fraccion_circulo"])
    origen = "AUTO" if tipo_pedido is TipoCamara.AUTO else "fijado"
    print(f"Paso 0: tipo de cámara {origen} -> {tipo.value}")

    # Paso 1: la señal según el tipo
    if tipo is TipoCamara.RASA:
        cielo = cielo_rasa(imagen, fraccion_circulo=parametros["fraccion_circulo"])
        senal = senal_rasa(imagen, fraccion_circulo=parametros["fraccion_circulo"])
        mostrar_en_gris(senal, "Paso 1 (RASA): imagen gris menos cielo")
        print(f"Paso 1: RASA -> cielo {cielo:.1f} ADU, sin realce")
        minimo = parametros["minimo_adu_rasa"]
    else:
        mapa, k = mapa_green_excess(imagen, fraccion_circulo=parametros["fraccion_circulo"])
        mostrar_en_gris(mapa, "Paso 1a (585MC): mapa greenExcess")
        senal = realzar_verde(mapa, umbral_ruido=parametros["umbral_ruido"],
                              gamma=parametros["gamma"])
        mostrar_en_gris(senal, "Paso 1b (585MC): greenExcess realzado")
        print(f"Paso 1: 585MC -> greenExcess (k = {k:.3f}) y realce")
        minimo = parametros["minimo_adu"]

    # Paso 2: ¿hay haz?
    if no_hay_haz(senal, minimo_adu=minimo):
        print(f"Paso 2: no hay haz (máximo suavizado por debajo de {minimo})")
        raise SystemExit
    print("Paso 2: hay haz")

    # Paso 3: agrupación más grande
    pixeles = encontrar_mancha_mas_grande(
        senal, sensibilidad_agrupacion=parametros["sensibilidad_agrupacion"])
    print(f"Paso 3: agrupación con {len(pixeles)} píxeles")

    # Paso 4: extremos
    extremos = encontrar_extremos_de_mancha(pixeles)
    print(f"Paso 4: extremos (rejilla reducida) {[(e.x, e.y) for e in extremos]}")

    # Paso 5: punta e inicio
    punta, inicio = separar_punta_e_inicio(extremos, senal)
    print(f"Paso 5: punta ({punta.x}, {punta.y}) intensidad {punta.intensidad:.2f}")
    print(f"        inicio ({inicio.x}, {inicio.y})")

    # Paso 6: imagen original
    resultado = convertir_a_imagen_completa(punta, inicio)
    print("Paso 6:", resultado)

    # Dibujado
    if tipo is TipoCamara.RASA:
        dibujar_haz_sobre_gris(senal, punta, inicio)
    else:
        dibujar_haz_sobre_color(imagen, punta, inicio)