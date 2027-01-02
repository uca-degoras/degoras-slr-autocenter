// libs/core/src/beam_detector.cpp
// Port de deteccion_haz.py (experimento 2026-12-13, issue 15 / #28).
// Cada función lleva el nombre de su equivalente en Python.
// Sin Qt, sin excepciones propias (no se lanza nada a propósito).

#include "degoras/core/beam_detector.hpp"   // declaraciones públicas de este módulo

#include <algorithm>     // std::min, std::max, std::clamp, std::sort, std::nth_element, std::max_element
#include <cmath>         // std::floor, std::exp, std::pow
#include <cstddef>       // std::size_t, std::ptrdiff_t
#include <cstdint>       // std::uint16_t
#include <optional>      // std::optional
#include <string>        // std::string (comparación de camera_id)
#include <utility>       // std::pair
#include <vector>        // std::vector

namespace degoras::core::beam {
namespace {   // todo lo de este bloque es interno al .cpp; no se exporta

// ===========================================================================
// MATRIZ AUXILIAR (equivale a los arrays de numpy)
// ===========================================================================

// Matriz bidimensional de doubles guardada por filas (fila mayor) en un vector plano.
struct Matrix {
    int rows = 0;                 // número de filas (alto)
    int cols = 0;                 // número de columnas (ancho)
    std::vector<double> data;     // rows * cols valores, fila a fila

    Matrix() = default;           // matriz vacía (0 x 0)

    // Entrada: filas r, columnas c y valor inicial (0 por defecto). Salida: matriz r x c rellena con valor.
    Matrix(int r, int c, double valor = 0.0)
        : rows(r), cols(c),
          data(static_cast<std::size_t>(r) * static_cast<std::size_t>(c), valor) {}

    // Entrada: fila r y columna c. Salida: índice lineal en data (fila * cols + columna).
    std::size_t indice(int r, int c) const {
        return static_cast<std::size_t>(r) * static_cast<std::size_t>(cols)   // saltar r filas completas
             + static_cast<std::size_t>(c);                                   // avanzar c columnas dentro de la fila
    }
    // Acceso de lectura y escritura al elemento (r, c).
    double& at(int r, int c) { return data[indice(r, c)]; }
    // Acceso de solo lectura al elemento (r, c).
    double at(int r, int c) const { return data[indice(r, c)]; }
};

// Un píxel de una agrupación, en coordenadas de la rejilla reducida (o de la imagen de trabajo).
struct Pixel {
    double intensidad = 0.0;   // intensidad relativa 0-1 (valor suavizado / máximo)
    int x = 0;                 // columna
    int y = 0;                 // fila
};

// ===========================================================================
// UTILIDADES (mediana y percentil con la misma semántica que numpy)
// ===========================================================================

// np.median. Entrada: vector por valor (se copia, el original no cambia). Salida: la mediana.
// Si el vector está vacío devuelve 0.
double mediana(std::vector<double> v) {
    if (v.empty()) return 0.0;                                        // sin datos, mediana 0
    const std::size_t n = v.size();                                   // número de elementos
    const auto medio = v.begin() + static_cast<std::ptrdiff_t>(n / 2); // posición del elemento central (por debajo de la mitad)
    std::nth_element(v.begin(), medio, v.end());                      // deja en *medio el valor que estaría ordenado ahí
    const double superior = *medio;                                   // valor central superior
    if (n % 2 == 1) return superior;                                  // impar: la mediana es ese valor
    const double inferior = *std::max_element(v.begin(), medio);      // par: el mayor de la mitad inferior
    return (inferior + superior) / 2.0;                               // par: media de los dos centrales
}

// np.percentile con interpolación lineal (método por defecto de numpy).
// Entrada: vector por valor y percentil p en 0-100. Salida: el valor interpolado en esa posición.
double percentil_lineal(std::vector<double> v, double p) {
    if (v.empty()) return 0.0;                                        // sin datos, 0
    std::sort(v.begin(), v.end());                                    // ordenar (hace falta la posición exacta)
    const std::size_t n = v.size();
    const double posicion = (p / 100.0) * static_cast<double>(n - 1); // posición fraccionaria en el vector ordenado
    const std::size_t inferior = static_cast<std::size_t>(std::floor(posicion));   // índice entero por debajo
    const std::size_t superior = std::min(inferior + 1, n - 1);       // índice por encima, sin salirse del vector
    const double fraccion = posicion - static_cast<double>(inferior); // parte decimal de la posición
    return v[inferior] + (v[superior] - v[inferior]) * fraccion;      // interpolación lineal
}

// ===========================================================================
// CARGA Y UTILIDADES
// ===========================================================================

// Máscara circular (mascara_circular). Entrada: alto, ancho y fracción del lado menor que ocupa el círculo.
// Salida: vector de alto*ancho booleanos, true dentro del círculo y false fuera.
// Si la fracción es 0, devuelve todo true (sin máscara).
std::vector<bool> mascara_circular(int alto, int ancho, double fraccion) {
    fraccion = std::clamp(fraccion, 0.0, 1.0);                        // limitar la fracción a [0, 1]
    std::vector<bool> mascara(static_cast<std::size_t>(alto) * static_cast<std::size_t>(ancho), true); // todo dentro por defecto
    if (fraccion == 0.0) return mascara;                              // sin círculo: máscara completa

    const double cy = (alto - 1) / 2.0;                               // centro vertical (coordenadas de píxel)
    const double cx = (ancho - 1) / 2.0;                              // centro horizontal
    const double radio = fraccion * static_cast<double>(std::min(alto, ancho)) / 2.0;  // radio del círculo en píxeles

    for (int y = 0; y < alto; ++y) {
        for (int x = 0; x < ancho; ++x) {
            const double dy = y - cy;                                 // distancia vertical al centro
            const double dx = x - cx;                                 // distancia horizontal al centro
            mascara[static_cast<std::size_t>(y) * static_cast<std::size_t>(ancho)
                    + static_cast<std::size_t>(x)] = (dx * dx + dy * dy <= radio * radio);  // dentro si está a distancia <= radio
        }
    }
    return mascara;
}

// cargar_imagen_gris. Entrada: fotograma y fracción del círculo.
// Salida: matriz de doubles en escala 0-255 con ceros fuera del círculo, o nullopt si el fotograma no es utilizable.
// Con 8 bits: px / 257 = valor original. Con 16 bits: px * 255 / 65535.
std::optional<Matrix> cargar_imagen_gris(const frame_source::Frame& frame, double fraccion_circulo) {
    const cv::Mat vista = frame.view();                               // matriz OpenCV CV_16UC1 que apunta a los píxeles (sin copiar)
    if (vista.empty() || vista.type() != CV_16UC1 || frame.white_level == 0) {
        return std::nullopt;                                          // sin píxeles, formato inesperado o nivel blanco nulo
    }

    const double divisor = static_cast<double>(frame_source::scale_factor(frame))   // 257 con 8 bits, 1 con 16 bits
                         * static_cast<double>(frame.white_level);                  // nivel de saturación del sensor
    const double factor = 255.0 / divisor;                            // factor que lleva cualquier valor a escala 0-255

    Matrix imagen(vista.rows, vista.cols);                            // matriz de trabajo del mismo tamaño
    for (int y = 0; y < vista.rows; ++y) {
        const auto* fila = vista.ptr<std::uint16_t>(y);               // puntero a la fila y de la imagen original
        for (int x = 0; x < vista.cols; ++x) {
            imagen.at(y, x) = static_cast<double>(fila[x]) * factor;  // convertir el píxel a double y escalarlo
        }
    }

    const auto dentro = mascara_circular(imagen.rows, imagen.cols, fraccion_circulo);  // qué píxeles están dentro del círculo
    for (std::size_t i = 0; i < dentro.size(); ++i) {
        if (!dentro[i]) imagen.data[i] = 0.0;                         // fuera del círculo se pone a cero
    }
    return imagen;                                                    // devolver la matriz escalada
}

// ===========================================================================
// PASO 1 (585MC): VERDE DE VERDAD Y REALCE
// ===========================================================================

// Planos R, G y B de un mosaico, cada uno de tamaño (alto/2) x (ancho/2).
struct Planos {
    Matrix rojo;    // plano R
    Matrix verde;   // plano G (media de los dos verdes del bloque 2x2)
    Matrix azul;    // plano B
};

// Desplazamiento (fila, columna) dentro de un bloque 2x2 del mosaico.
struct Desplazamiento {
    int fila;       // 0 o 1
    int columna;    // 0 o 1
};

// Posición de R, G1, G2 y B dentro del bloque 2x2, según el patrón del píxel (0,0).
// Para RGGB coincide con el Python: R(0,0), G(0,1) y G(1,0), B(1,1).
struct Mosaico {
    Desplazamiento r;     // posición del rojo
    Desplazamiento g1;    // primer verde
    Desplazamiento g2;    // segundo verde
    Desplazamiento b;     // posición del azul
};

// Entrada: patrón Bayer del píxel (0,0). Salida: las cuatro posiciones del bloque, o nullopt si no es Bayer.
std::optional<Mosaico> mosaico_de(frame_source::PixelFormat formato) {
    using PF = frame_source::PixelFormat;                             // alias para escribir menos
    switch (formato) {
        case PF::BayerRGGB: return Mosaico{{0, 0}, {0, 1}, {1, 0}, {1, 1}};   // R G / G B
        case PF::BayerGRBG: return Mosaico{{0, 1}, {0, 0}, {1, 1}, {1, 0}};   // G R / B G
        case PF::BayerGBRG: return Mosaico{{1, 0}, {0, 0}, {1, 1}, {0, 1}};   // G B / R G
        case PF::BayerBGGR: return Mosaico{{1, 1}, {0, 1}, {1, 0}, {0, 0}};   // B G / G R
        default:            return std::nullopt;   // Mono u otro patrón: no hay color que separar
    }
}

// Extrae un plano del mosaico: toma cada píxel (2i + fila, 2j + columna). Entrada: matriz cruda y desplazamiento. Salida: plano de (alto/2) x (ancho/2).
Matrix plano_de(const Matrix& raw, Desplazamiento d) {
    const int filas = raw.rows / 2;                                   // filas del plano (medio alto)
    const int columnas = raw.cols / 2;                                // columnas del plano (medio ancho)
    Matrix plano(filas, columnas);                                    // plano vacío del tamaño correcto
    for (int i = 0; i < filas; ++i) {
        for (int j = 0; j < columnas; ++j) {
            plano.at(i, j) = raw.at(2 * i + d.fila, 2 * j + d.columna);   // píxel del bloque (i, j) en la posición indicada
        }
    }
    return plano;
}

// Separa el mosaico en planos R, G y B.
// Entrada: matriz cruda y patrón. Salida: los tres planos, o nullopt si las dimensiones son impares o el patrón no es Bayer.
// Equivale a: rojo = raw[0::2, 0::2], verde = (G1 + G2) / 2, azul = raw[1::2, 1::2].
// Con dimensiones impares el Python fallaría; aquí se devuelve nullopt.
std::optional<Planos> planos_de(const Matrix& raw, frame_source::PixelFormat formato) {
    if (raw.rows % 2 != 0 || raw.cols % 2 != 0) return std::nullopt;  // dimensiones impares: no se procesa
    const auto mosaico = mosaico_de(formato);                         // posiciones del patrón
    if (!mosaico) return std::nullopt;                                // patrón no Bayer

    Planos p{plano_de(raw, mosaico->r), plano_de(raw, mosaico->b), plano_de(raw, mosaico->b)};  // construcción inicial (ver observación)
    const Matrix g1 = plano_de(raw, mosaico->g1);                     // primer plano verde
    const Matrix g2 = plano_de(raw, mosaico->g2);                     // segundo plano verde
    p.rojo = plano_de(raw, mosaico->r);                               // plano rojo (se reasigna)
    p.azul = plano_de(raw, mosaico->b);                               // plano azul (se reasigna)
    p.verde = Matrix(g1.rows, g1.cols);                               // plano verde vacío del tamaño correcto
    for (std::size_t i = 0; i < g1.data.size(); ++i) {
        p.verde.data[i] = (g1.data[i] + g2.data[i]) / 2.0;            // verde = media de los dos verdes
    }
    return p;
}

// calcular_verde_de_mas: exceso de verde respecto a la referencia (R+B)/2, ajustado por la mediana del cielo.
// Entrada: planos R, G, B; umbral de exceso relativo; fracción del círculo.
// Salida: matriz con el exceso (en unidades de G) donde el exceso relativo supera el umbral, y 0 en el resto y fuera del círculo.
Matrix calcular_verde_de_mas(const Planos& p, double umbral, double fraccion_circulo) {
    const int alto = p.rojo.rows;                                     // alto de los planos
    const int ancho = p.rojo.cols;                                    // ancho de los planos
    const auto dentro = mascara_circular(alto, ancho, fraccion_circulo);  // máscara del círculo

    // referencia = (R + B) / 2
    Matrix referencia(alto, ancho);                                   // referencia de color
    std::vector<double> verde_dentro;                                 // valores de G dentro del círculo (para la mediana)
    std::vector<double> referencia_dentro;                            // valores de la referencia dentro del círculo
    for (std::size_t i = 0; i < referencia.data.size(); ++i) {
        referencia.data[i] = (p.rojo.data[i] + p.azul.data[i]) / 2.0; // referencia del píxel i
        if (dentro[i]) {
            verde_dentro.push_back(p.verde.data[i]);                  // guardar G del píxel dentro del círculo
            referencia_dentro.push_back(referencia.data[i]);          // guardar la referencia del píxel dentro del círculo
        }
    }

    // factor_cielo = mediana(G) / max(mediana(referencia), 1e-9), dentro del círculo
    const double factor_cielo = mediana(verde_dentro) / std::max(mediana(referencia_dentro), 1e-9);  // escala del verde respecto al color de referencia en el cielo

    Matrix resultado(alto, ancho, 0.0);                               // salida inicializada a cero
    for (std::size_t i = 0; i < resultado.data.size(); ++i) {
        if (!dentro[i]) continue;                                     // fuera del círculo no se calcula (queda a 0)
        const double referencia_ajustada = std::max(factor_cielo * referencia.data[i], 1e-9);  // referencia escalada al verde del cielo, nunca 0
        const double exceso = p.verde.data[i] - referencia_ajustada;  // cuánto supera el verde a su referencia
        const double exceso_relativo = exceso / referencia_ajustada;  // exceso en proporción a la referencia
        resultado.data[i] = (exceso_relativo > umbral) ? exceso : 0.0; // se conserva solo si supera el umbral
    }
    return resultado;
}

// realzar_verde: resta el suelo de ruido, normaliza por el percentil 99.5, aplica gamma y escala a 255.
// Entrada: exceso, umbral de ruido y gamma. Salida: señal en escala 0-255 (todo 0 si no hay nada por encima del ruido).
Matrix realzar_verde(const Matrix& exceso, double umbral_ruido, double gamma) {
    Matrix util(exceso.rows, exceso.cols);                            // matriz útil (exceso menos ruido)
    for (std::size_t i = 0; i < util.data.size(); ++i) {
        util.data[i] = std::max(exceso.data[i] - umbral_ruido, 0.0);  // restar ruido y no bajar de 0
    }

    const double referencia = percentil_lineal(util.data, 99.5);      // valor alto de referencia (casi el máximo, robusto a picos)
    Matrix salida(exceso.rows, exceso.cols, 0.0);                     // salida a cero
    if (referencia <= 0.0) return salida;                             // si no hay señal, devolver ceros

    for (std::size_t i = 0; i < salida.data.size(); ++i) {
        const double normalizada = std::clamp(util.data[i] / referencia, 0.0, 1.0);  // llevar a 0-1 y recortar
        salida.data[i] = std::pow(normalizada, gamma) * 255.0;        // realce gamma y escala a 0-255
    }
    return salida;
}

// ===========================================================================
// RASA: REDUCCIÓN, CIELO Y SEÑAL
// ===========================================================================

// reducir_2x2: promedia cada bloque 2x2. Entrada: matriz cruda. Salida: matriz de (alto/2) x (ancho/2).
// Si alto o ancho son impares, descarta la última fila/columna.
Matrix reducir_2x2(const Matrix& raw) {
    const int filas = raw.rows / 2;                                   // filas de la rejilla reducida
    const int columnas = raw.cols / 2;                                // columnas de la rejilla reducida
    Matrix bloques(filas, columnas);                                  // rejilla reducida
    for (int i = 0; i < filas; ++i) {
        for (int j = 0; j < columnas; ++j) {
            const double suma = raw.at(2 * i, 2 * j) + raw.at(2 * i, 2 * j + 1)
                              + raw.at(2 * i + 1, 2 * j) + raw.at(2 * i + 1, 2 * j + 1);  // suma de los 4 píxeles del bloque
            bloques.at(i, j) = suma / 4.0;                            // media del bloque
        }
    }
    return bloques;
}

// cielo_rasa: mediana de la rejilla reducida dentro del círculo. Entrada: rejilla y fracción. Salida: valor del cielo.
double cielo_rasa(const Matrix& bloques, double fraccion_circulo) {
    const auto dentro = mascara_circular(bloques.rows, bloques.cols, fraccion_circulo);  // máscara sobre la rejilla reducida
    std::vector<double> valores;                                      // valores dentro del círculo
    for (std::size_t i = 0; i < dentro.size(); ++i) {
        if (dentro[i]) valores.push_back(bloques.data[i]);            // guardar solo los de dentro
    }
    return mediana(valores);                                          // el cielo es la mediana de esos valores
}

// senal_rasa: rejilla reducida menos el cielo, sin negativos. Fuera del círculo, cero.
// Entrada: matriz cruda y fracción. Salida: señal de (alto/2) x (ancho/2).
Matrix senal_rasa(const Matrix& raw, double fraccion_circulo) {
    const Matrix bloques = reducir_2x2(raw);                          // reducir a la mitad de resolución
    const auto dentro = mascara_circular(bloques.rows, bloques.cols, fraccion_circulo);  // máscara sobre la rejilla
    const double cielo = cielo_rasa(bloques, fraccion_circulo);       // nivel del cielo

    Matrix senal(bloques.rows, bloques.cols, 0.0);                    // señal inicializada a cero
    for (std::size_t i = 0; i < senal.data.size(); ++i) {
        if (dentro[i]) senal.data[i] = std::max(bloques.data[i] - cielo, 0.0);  // píxel menos cielo, nunca negativo
    }
    return senal;
}

// ===========================================================================
// SUAVIZADO (scipy.ndimage.gaussian_filter, sigma = 2)
// ===========================================================================

// Núcleo gaussiano 1D igual que scipy. Entrada: sigma. Salida: pesos de tamaño 2*radio+1, suman 1.
// radio = int(4 * sigma + 0.5), para sigma 2 vale 8.
std::vector<double> nucleo_gaussiano(double sigma) {
    const int radio = static_cast<int>(4.0 * sigma + 0.5);            // radio del núcleo (truncate = 4 de scipy)
    std::vector<double> pesos(static_cast<std::size_t>(2 * radio + 1));  // un peso por posición del núcleo
    double suma = 0.0;                                                // suma de pesos antes de normalizar
    for (int k = -radio; k <= radio; ++k) {
        const double w = std::exp(-0.5 * static_cast<double>(k * k) / (sigma * sigma));  // valor de la gaussiana en k
        pesos[static_cast<std::size_t>(k + radio)] = w;               // guardar con índice desplazado a partir de 0
        suma += w;                                                    // acumular para normalizar
    }
    for (double& w : pesos) w /= suma;                                // normalizar para que sumen 1
    return pesos;
}

// Modo 'reflect' de scipy. Entrada: índice i (puede salirse del rango) y tamaño n. Salida: índice válido en [0, n).
// Ejemplo con n = 4: ... 1 0 | 0 1 2 3 | 3 2 1 0 ...
int indice_reflejado(int i, int n) {
    const int periodo = 2 * n;                                        // el patrón se repite cada 2n posiciones
    i %= periodo;                                                     // reducir al periodo
    if (i < 0) i += periodo;                                          // los índices negativos también se llevan al periodo
    if (i >= n) i = periodo - 1 - i;                                  // la segunda mitad del periodo se refleja
    return i;
}

// gaussian_filter: suavizado separable, primero filas y después columnas, como en scipy.
// Entrada: matriz y sigma. Salida: matriz suavizada del mismo tamaño.
Matrix gaussian_filter(const Matrix& in, double sigma) {
    const auto pesos = nucleo_gaussiano(sigma);                       // pesos del núcleo 1D
    const int radio = static_cast<int>((pesos.size() - 1) / 2);       // radio derivado del tamaño del núcleo

    Matrix tmp(in.rows, in.cols, 0.0);                                // resultado intermedio (paso por filas)
    for (int r = 0; r < in.rows; ++r) {
        for (int c = 0; c < in.cols; ++c) {
            double acumulado = 0.0;
            for (int k = -radio; k <= radio; ++k) {
                acumulado += pesos[static_cast<std::size_t>(k + radio)]
                           * in.at(indice_reflejado(r + k, in.rows), c);   // peso * píxel vecino en vertical, con borde reflejado
            }
            tmp.at(r, c) = acumulado;
        }
    }

    Matrix salida(in.rows, in.cols, 0.0);                             // resultado final (paso por columnas)
    for (int r = 0; r < in.rows; ++r) {
        for (int c = 0; c < in.cols; ++c) {
            double acumulado = 0.0;
            for (int k = -radio; k <= radio; ++k) {
                acumulado += pesos[static_cast<std::size_t>(k + radio)]
                           * tmp.at(r, indice_reflejado(c + k, in.cols));  // peso * píxel vecino en horizontal, con borde reflejado
            }
            salida.at(r, c) = acumulado;
        }
    }
    return salida;
}

// ===========================================================================
// PASO 2: ¿HAY HAZ?
// ===========================================================================

// no_hay_haz. Entrada: señal y mínimo de intensidad. Salida: true si el máximo suavizado no llega al mínimo.
bool no_hay_haz(const Matrix& senal, double minimo) {
    const Matrix suavizada = gaussian_filter(senal, 2.0);             // suavizar la señal (sigma 2)
    const double maximo = *std::max_element(suavizada.data.begin(), suavizada.data.end());  // valor más alto
    return maximo < minimo;                                           // sin haz si el máximo es menor que el mínimo
}

// ===========================================================================
// PASO 3: LA AGRUPACIÓN MÁS GRANDE
// ===========================================================================

// Resultado del etiquetado: cada píxel tiene una etiqueta y cada etiqueta tiene su tamaño.
struct Etiquetado {
    std::vector<int> etiqueta;          // etiqueta de cada píxel: 0 = fondo, 1..n = agrupaciones
    std::vector<std::size_t> tamanos;   // tamanos[k] = número de píxeles de la etiqueta k (el índice 0 no se usa)
};

// Etiquetado de componentes conectadas con 8 vecinos (ndimage.label).
// Entrada: máscara binaria, alto y ancho. Salida: etiquetas y tamaños.
// Las etiquetas se numeran en orden de aparición al barrer filas, igual que scipy, para que el empate del argmax elija la misma agrupación.
Etiquetado etiquetar_8_vecinos(const std::vector<bool>& mascara, int alto, int ancho) {
    Etiquetado e;                                                     // resultado
    e.etiqueta.assign(mascara.size(), 0);                             // todo el fondo al inicio
    e.tamanos.assign(1, 0);                                           // el índice 0 queda reservado para el fondo

    for (int r = 0; r < alto; ++r) {
        for (int c = 0; c < ancho; ++c) {
            const std::size_t inicio = static_cast<std::size_t>(r) * static_cast<std::size_t>(ancho)
                                     + static_cast<std::size_t>(c);   // índice lineal del píxel de inicio
            if (!mascara[inicio] || e.etiqueta[inicio] != 0) continue;   // ignorar fondo y píxeles ya etiquetados

            const int id = static_cast<int>(e.tamanos.size());        // nueva etiqueta = siguiente número libre
            e.tamanos.push_back(0);                                   // tamaño inicial 0 para la nueva etiqueta
            std::vector<std::size_t> pila{inicio};                    // pila para recorrer la agrupación (búsqueda en profundidad)
            e.etiqueta[inicio] = id;                                  // marcar el inicio con la nueva etiqueta

            while (!pila.empty()) {
                const std::size_t actual = pila.back();               // tomar el píxel de la cima
                pila.pop_back();
                ++e.tamanos[static_cast<std::size_t>(id)];            // contar el píxel en su agrupación
                const int ar = static_cast<int>(actual / static_cast<std::size_t>(ancho));  // fila del píxel actual
                const int ac = static_cast<int>(actual % static_cast<std::size_t>(ancho));  // columna del píxel actual
                for (int dr = -1; dr <= 1; ++dr) {
                    for (int dc = -1; dc <= 1; ++dc) {                // los 8 vecinos (dr = dc = 0 es el propio píxel)
                        const int nr = ar + dr;                       // fila del vecino
                        const int nc = ac + dc;                       // columna del vecino
                        if (nr < 0 || nr >= alto || nc < 0 || nc >= ancho) continue;  // vecino fuera de la imagen
                        const std::size_t vecino = static_cast<std::size_t>(nr) * static_cast<std::size_t>(ancho)
                                                 + static_cast<std::size_t>(nc);   // índice lineal del vecino
                        if (mascara[vecino] && e.etiqueta[vecino] == 0) {  // vecino dentro de la máscara y aún sin etiqueta
                            e.etiqueta[vecino] = id;                  // asignarle la misma etiqueta
                            pila.push_back(vecino);                   // y explorar sus vecinos después
                        }
                    }
                }
            }
        }
    }
    return e;
}

// encontrar_mancha_mas_grande: píxeles de la agrupación conectada más grande.
// Entrada: señal y sensibilidad. Salida: píxeles (intensidad relativa, x, y) de esa agrupación, o vacío si no hay.
// fraccion = 0.95 - 0.9 * sensibilidad (0 -> 95 %; 0.5 -> 50 %; 1 -> 5 %).
std::vector<Pixel> encontrar_mancha_mas_grande(const Matrix& senal, double sensibilidad_agrupacion) {
    const double sensibilidad = std::clamp(sensibilidad_agrupacion, 0.0, 1.0);  // limitar a [0, 1]
    const double fraccion = 0.95 - 0.9 * sensibilidad;                // umbral relativo al máximo

    const Matrix suavizada = gaussian_filter(senal, 2.0);             // suavizar la señal (sigma 2)
    const double maximo = *std::max_element(suavizada.data.begin(), suavizada.data.end());  // máximo de la señal suavizada
    if (maximo <= 0.0) return {};                                     // sin señal positiva, no hay agrupación

    std::vector<bool> mascara(suavizada.data.size());                 // máscara binaria de lo que supera el umbral
    for (std::size_t i = 0; i < mascara.size(); ++i) {
        mascara[i] = suavizada.data[i] >= fraccion * maximo;          // true si el píxel llega al umbral relativo
    }

    const Etiquetado e = etiquetar_8_vecinos(mascara, suavizada.rows, suavizada.cols);  // agrupaciones conectadas
    if (e.tamanos.size() < 2) return {};                              // no hay ninguna agrupación (solo el fondo)

    // argmax de tamanos: primera etiqueta con el máximo tamaño
    std::size_t elegida = 1;                                          // empezar con la primera agrupación
    for (std::size_t k = 2; k < e.tamanos.size(); ++k) {
        if (e.tamanos[k] > e.tamanos[elegida]) elegida = k;           // estrictamente mayor: en empate gana la primera
    }

    std::vector<Pixel> pixeles;                                       // píxeles de la agrupación elegida
    pixeles.reserve(e.tamanos[elegida]);                              // reservar el tamaño exacto
    for (int r = 0; r < suavizada.rows; ++r) {                        // recorrer en orden de filas, como np.nonzero
        for (int c = 0; c < suavizada.cols; ++c) {
            const std::size_t i = suavizada.indice(r, c);             // índice lineal del píxel
            if (e.etiqueta[i] == static_cast<int>(elegida)) {
                pixeles.push_back(Pixel{suavizada.data[i] / maximo, c, r});  // guardar intensidad relativa, columna y fila
            }
        }
    }
    return pixeles;
}

// ===========================================================================
// PASO 4: LOS DOS EXTREMOS
// ===========================================================================

// encontrar_extremos_de_mancha. Entrada: píxeles de la agrupación. Salida: par de extremos (A, B).
// Dos pasadas: desde el píxel 0 se busca el más lejano (A); desde A, el más lejano (B).
// Con empates, gana el primero (igual que argmax).
std::pair<Pixel, Pixel> encontrar_extremos_de_mancha(const std::vector<Pixel>& pixeles) {
    // Lambda: índice del píxel más lejano de pixeles[origen]. Usa distancia al cuadrado (sin raíz).
    auto indice_mas_lejano = [&pixeles](std::size_t origen) {
        long long mejor = -1;                                         // mayor distancia al cuadrado encontrada
        std::size_t indice = 0;                                       // índice del píxel que la da
        for (std::size_t i = 0; i < pixeles.size(); ++i) {
            const long long dx = pixeles[i].x - pixeles[origen].x;    // diferencia horizontal
            const long long dy = pixeles[i].y - pixeles[origen].y;    // diferencia vertical
            const long long distancia2 = dx * dx + dy * dy;           // distancia al cuadrado
            if (distancia2 > mejor) {                                 // estrictamente mayor: en empate gana el primero
                mejor = distancia2;
                indice = i;
            }
        }
        return indice;
    };

    const std::size_t a = indice_mas_lejano(0);                       // primer extremo: el más lejano del píxel 0
    const std::size_t b = indice_mas_lejano(a);                       // segundo extremo: el más lejano de A
    return {pixeles[a], pixeles[b]};
}

// ===========================================================================
// PASO 5: CUÁL ES LA PUNTA
// ===========================================================================

// brillo_entorno: brillo medio de un cuadrado de (2 * radio + 1) píxeles centrado en (x, y), recortado a la imagen.
// Entrada: señal, coordenadas y radio (3 por defecto). Salida: media de esa ventana.
double brillo_entorno(const Matrix& senal, int x, int y, int radio = 3) {
    const int y0 = std::max(0, y - radio);                            // fila inicial de la ventana, sin salirse
    const int y1 = std::min(senal.rows, y + radio + 1);               // fila final (exclusiva)
    const int x0 = std::max(0, x - radio);                            // columna inicial
    const int x1 = std::min(senal.cols, x + radio + 1);               // columna final (exclusiva)

    double suma = 0.0;                                                // suma de valores de la ventana
    int cuenta = 0;                                                   // número de píxeles sumados
    for (int r = y0; r < y1; ++r) {
        for (int c = x0; c < x1; ++c) {
            suma += senal.at(r, c);
            ++cuenta;
        }
    }
    return cuenta > 0 ? suma / cuenta : 0.0;                          // media, o 0 si la ventana está vacía
}

// separar_punta_e_inicio. Entrada: par de extremos y señal. Salida: (punta, inicio).
// La punta es el extremo con más brillo alrededor. En empate, la punta es A.
std::pair<Pixel, Pixel> separar_punta_e_inicio(const std::pair<Pixel, Pixel>& extremos,
                                               const Matrix& senal) {
    const auto& [a, b] = extremos;                                    // desempaquetar los dos extremos
    const double brillo_a = brillo_entorno(senal, a.x, a.y);          // brillo alrededor de A
    const double brillo_b = brillo_entorno(senal, b.x, b.y);          // brillo alrededor de B
    if (brillo_a >= brillo_b) return {a, b};                          // A más brillante (o empate): A es la punta
    return {b, a};                                                    // B más brillante: B es la punta
}

// ===========================================================================
// PASO 6: COORDENADAS EN LA IMAGEN ORIGINAL
// ===========================================================================

// Un píxel reducido (x, y) es el bloque 2x2 que empieza en (2x, 2y); su centro está en (2x + 0.5, 2y + 0.5).
// Entrada: píxel reducido. Salida: coordenada X (o Y) en la imagen original.
double a_imagen_completa_x(const Pixel& p) { return 2.0 * p.x + 0.5; }  // columna original
double a_imagen_completa_y(const Pixel& p) { return 2.0 * p.y + 0.5; }  // fila original

}  // namespace

// ===========================================================================
// API PÚBLICA
// ===========================================================================

// camera_kind. Entrada: fotograma. Salida: tipo de cámara según series->camera_id, o nullopt si no se reconoce.
std::optional<CameraKind> camera_kind(const frame_source::Frame& frame) noexcept {
    if (!frame.series) return std::nullopt;                           // sin metadatos de serie no se puede decidir
    const std::string& id = frame.series->camera_id;                  // identificador de la cámara (referencia, sin copiar)
    if (id == "ASI2600MM") return CameraKind::Rasa;                   // RASA
    if (id == "ASI585MC") return CameraKind::Mc585;                   // 585MC
    return std::nullopt;                                              // cualquier otra cámara no se procesa
}

// Constructor: guarda los parámetros. No hace ningún cálculo.
BeamDetector::BeamDetector(BeamParams params) : params_(params) {}

// detect: flujo completo (ejecutar_pipeline + detectar_haz_verde del Python).
// Entrada: fotograma. Salida: nullopt si no hay haz, o la punta en píxeles de la imagen original.
std::optional<BeamDetection> BeamDetector::detect(const frame_source::Frame& frame) const {
    const auto kind = camera_kind(frame);                             // 1. elegir rama según la cámara
    if (!kind) return std::nullopt;                                   // cámara desconocida: sin resultado

    const auto raw = cargar_imagen_gris(frame, params_.circle_fraction);  // 2. imagen en escala 0-255 con máscara circular
    if (!raw) return std::nullopt;                                    // fotograma no utilizable

    Matrix senal;                                                     // 3. señal a analizar (se rellena según la rama)
    double minimo = 0.0;                                              // intensidad mínima que debe alcanzar la señal

    if (*kind == CameraKind::Rasa) {
        senal = senal_rasa(*raw, params_.circle_fraction);            // RASA: reducir y restar el cielo
        minimo = params_.min_intensity_rasa;                          // umbral propio de la RASA
    } else {
        const auto planos = planos_de(*raw, frame.pixel_format);      // 585MC: separar R, G y B según el patrón Bayer
        if (!planos) return std::nullopt;                             // dimensiones impares o patrón no Bayer
        const Matrix exceso = calcular_verde_de_mas(*planos, params_.green_ratio_threshold,
                                                    params_.circle_fraction);   // exceso de verde
        senal = realzar_verde(exceso, params_.noise_floor, params_.gamma);      // normalizar y realzar
        minimo = params_.min_intensity_mc585;                         // umbral propio de la 585MC
    }

    if (no_hay_haz(senal, minimo)) return std::nullopt;               // 4. sin haz si el máximo no llega al mínimo

    const auto pixeles = encontrar_mancha_mas_grande(senal, params_.grouping_sensitivity);  // 5. agrupación más grande
    if (pixeles.empty()) return std::nullopt;                         // sin agrupación: sin haz

    const auto extremos = encontrar_extremos_de_mancha(pixeles);      // 6. los dos extremos de la agrupación
    const auto [punta, inicio] = separar_punta_e_inicio(extremos, senal);  // 7. cuál de los dos es la punta
    (void)inicio;   // el contrato solo guarda la punta; el inicio queda interno

    BeamDetection resultado;                                          // 8. resultado del contrato
    resultado.tip_x_px = a_imagen_completa_x(punta);                  // punta en la columna de la imagen original
    resultado.tip_y_px = a_imagen_completa_y(punta);                  // punta en la fila de la imagen original
    return resultado;
}

}  // namespace degoras::core::beam