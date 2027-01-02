# Detector del haz láser (C++)

**Ficheros:** `libs/core/include/degoras/core/beam_detector.hpp` y `libs/core/src/beam_detector.cpp`
**Origen:** port de `deteccion_haz.py` (experimento 2026-12-13, issue 15 / #28, issue 44 de la fase de implementación).
**Espacio de nombres:** `degoras::core::beam`

Este documento describe el módulo tal como está en el repositorio. Cada función del `.cpp` tiene el mismo nombre que su equivalente en Python.

---

## 1. Visión general

`BeamDetector::detect` recibe un fotograma y devuelve:

- `std::nullopt` si no hay haz, o si el fotograma no es utilizable.
- `BeamDetection { tip_x_px, tip_y_px }` con la punta del haz en píxeles de la imagen original, si hay haz.

Flujo interno:

1. **Elegir rama** según la cámara (`camera_kind`).
2. **Cargar la imagen** en escala 0-255 y poner a cero lo que queda fuera del círculo (`cargar_imagen_gris`).
3. **Construir la señal:**
   - 585MC: separar R, G y B (`planos_de`), calcular el exceso de verde (`calcular_verde_de_mas`) y realzarlo (`realzar_verde`).
   - RASA: reducir 2×2 y restar el cielo (`senal_rasa`).
4. **Comprobar si hay haz** (`no_hay_haz`): el máximo de la señal suavizada debe llegar al mínimo de la rama.
5. **Buscar la agrupación más grande** (`encontrar_mancha_mas_grande`).
6. **Buscar los dos extremos** de esa agrupación (`encontrar_extremos_de_mancha`).
7. **Decidir cuál es la punta** (`separar_punta_e_inicio`).
8. **Pasar a coordenadas de la imagen original** (`a_imagen_completa_x/y`).

---

## 2. Cabecera pública (`beam_detector.hpp`)

### 2.1 Tipos

#### `enum class CameraKind { Rasa, Mc585 };`

Tipo de cámara que determina el algoritmo.

| Valor | Cámara | Resultado geométrico esperado |
|---|---|---|
| `Rasa` | ASI2600MM | Cono con punta |
| `Mc585` | ASI585MC | Segmento (dos extremos) |

#### `struct BeamParams`

Parámetros ajustables. Los valores por defecto son los de `PARAMETROS_DEFECTO` del experimento. Los umbrales de intensidad están en escala 0-255.

| Campo | Valor por defecto | Python | Significado |
|---|---|---|---|
| `green_ratio_threshold` | 0.35 | `umbral_verde` | Exceso relativo de verde mínimo para contar un píxel (585MC). |
| `noise_floor` | 11.5 | `umbral_ruido` | Se resta al exceso antes de normalizar (585MC). |
| `gamma` | 0.20 | `gamma` | Exponente del realce no lineal (585MC). |
| `min_intensity_mc585` | 60.0 | `minimo_adu` | Máximo suavizado mínimo para declarar haz (585MC). |
| `min_intensity_rasa` | 10.0 | `minimo_adu_rasa` | Máximo suavizado mínimo para declarar haz (RASA). |
| `circle_fraction` | 0.85 | `fraccion_circulo` | Fracción del lado menor que ocupa el círculo de la lente. |
| `grouping_sensitivity` | 0.88 | `sensibilidad_agrupacion` | 0 = agrupación estricta, 1 = laxa. Umbral relativo = 0.95 − 0.9 × sensibilidad. |

### 2.2 Funciones y clases públicas

#### `std::optional<CameraKind> camera_kind(const frame_source::Frame& frame) noexcept;`

- **Recibe:** el fotograma (solo lectura).
- **Devuelve:** `CameraKind::Rasa` si `series->camera_id == "ASI2600MM"`, `CameraKind::Mc585` si es `"ASI585MC"`, o `std::nullopt` en cualquier otro caso (incluido `series == nullptr`).
- **Notas:** es `noexcept` porque solo compara cadenas.

#### `class BeamDetector`

Detector del haz. Guarda los parámetros y no tiene estado entre fotogramas.

##### `explicit BeamDetector(BeamParams params = {});`

- **Recibe:** los parámetros (por defecto, los del experimento).
- **Devuelve:** nada.
- **Notas:** no hace cálculos.

##### `std::optional<BeamDetection> detect(const frame_source::Frame& frame) const;`

- **Recibe:** el fotograma (solo lectura).
- **Devuelve:**
  - `std::nullopt` si: la cámara no se reconoce, la imagen no es utilizable, el patrón Bayer no es válido (585MC), no hay haz, o no hay agrupación.
  - `BeamDetection` con `tip_x_px` y `tip_y_px` en píxeles de la imagen original si hay haz.
- **Notas:** no es `noexcept`, porque puede reservar memoria. La barrera de excepciones está en el pipeline (ver `detector.hpp`).

---

## 3. Implementación (`beam_detector.cpp`)

Todo lo de este apartado está en un espacio de nombres anónimo: es interno al `.cpp`.

### 3.1 Tipos auxiliares

#### `struct Matrix`

Matriz de `double` guardada por filas en un `std::vector` plano.

| Miembro | Descripción |
|---|---|
| `int rows`, `int cols` | Alto y ancho. |
| `std::vector<double> data` | `rows * cols` valores, fila a fila. |
| `Matrix(int r, int c, double valor = 0.0)` | Crea una matriz r × c rellena con `valor`. |
| `std::size_t indice(int r, int c) const` | Índice lineal de (r, c): `r * cols + c`. |
| `double& at(int r, int c)` / `double at(...) const` | Acceso al elemento (r, c). |

#### `struct Pixel`

Un píxel de una agrupación, en coordenadas de la rejilla de trabajo.

| Campo | Descripción |
|---|---|
| `double intensidad` | Intensidad relativa 0-1 (valor suavizado / máximo). |
| `int x`, `int y` | Columna y fila. |

### 3.2 Utilidades estadísticas

#### `double mediana(std::vector<double> v)`

- **Recibe:** vector por valor (se copia; el original no cambia).
- **Devuelve:** la mediana. Si el vector está vacío, devuelve 0.
- **Cómo funciona:** `std::nth_element` para el elemento central; en número par, media de los dos centrales. Igual que `np.median`.

#### `double percentil_lineal(std::vector<double> v, double p)`

- **Recibe:** vector por valor y percentil `p` en 0-100.
- **Devuelve:** el valor en la posición `p/100 * (n − 1)` del vector ordenado, con interpolación lineal. Si el vector está vacío, devuelve 0.
- **Cómo funciona:** ordena y reparte la posición entre los dos índices vecinos. Igual que `np.percentile` por defecto.

### 3.3 Carga de la imagen

#### `std::vector<bool> mascara_circular(int alto, int ancho, double fraccion)`

- **Recibe:** alto, ancho y fracción del lado menor (se limita a [0, 1]).
- **Devuelve:** vector de `alto * ancho` booleanos, `true` dentro del círculo.
- **Cómo funciona:** centro en `((ancho−1)/2, (alto−1)/2)`, radio = `fracción * min(alto, ancho) / 2`. Si la fracción es 0, devuelve todo `true`.

#### `std::optional<Matrix> cargar_imagen_gris(const frame_source::Frame& frame, double fraccion_circulo)`

- **Recibe:** el fotograma y la fracción del círculo.
- **Devuelve:** matriz en escala 0-255 con ceros fuera del círculo, o `nullopt` si la vista está vacía, el tipo no es `CV_16UC1` o `white_level` es 0.
- **Cómo funciona:**
  - Obtiene la vista OpenCV del fotograma (sin copiar).
  - Multiplica cada píxel por `255 / (scale_factor × white_level)`. Con 8 bits: `px / 257`. Con 16 bits: `px × 255 / 65535`.
  - Pone a cero lo que queda fuera del círculo.

### 3.4 585MC: planos y verde

#### `struct Planos`

Tres matrices de tamaño (alto/2) × (ancho/2): `rojo`, `verde` y `azul`.

#### `struct Desplazamiento`

Posición `(fila, columna)` de 0 o 1 dentro de un bloque 2×2.

#### `struct Mosaico`

Cuatro desplazamientos: `r`, `g1`, `g2` y `b`.

#### `std::optional<Mosaico> mosaico_de(frame_source::PixelFormat formato)`

- **Recibe:** el patrón Bayer del píxel (0,0).
- **Devuelve:** las posiciones de R, G1, G2 y B, o `nullopt` si el patrón no es Bayer.

| Patrón | Bloque 2×2 |
|---|---|
| RGGB | R G / G B |
| GRBG | G R / B G |
| GBRG | G B / R G |
| BGGR | B G / G R |

#### `Matrix plano_de(const Matrix& raw, Desplazamiento d)`

- **Recibe:** la matriz cruda y un desplazamiento.
- **Devuelve:** el plano formado por los píxeles `(2i + fila, 2j + columna)`, de tamaño (alto/2) × (ancho/2).

#### `std::optional<Planos> planos_de(const Matrix& raw, frame_source::PixelFormat formato)`

- **Recibe:** la matriz cruda y el patrón Bayer.
- **Devuelve:** los planos R, G (media de G1 y G2) y B, o `nullopt` si las dimensiones son impares o el patrón no es Bayer.

#### `Matrix calcular_verde_de_mas(const Planos& p, double umbral, double fraccion_circulo)`

- **Recibe:** los planos, el umbral de exceso relativo y la fracción del círculo.
- **Devuelve:** matriz con el exceso de verde donde el exceso relativo supera el umbral, y 0 en el resto y fuera del círculo.
- **Cómo funciona:**
  1. Referencia = (R + B) / 2.
  2. `factor_cielo = mediana(G) / max(mediana(referencia), 1e-9)`, dentro del círculo.
  3. Referencia ajustada = `max(factor_cielo × referencia, 1e-9)`.
  4. Exceso = G − referencia ajustada. Se conserva si `exceso / referencia_ajustada > umbral`.

#### `Matrix realzar_verde(const Matrix& exceso, double umbral_ruido, double gamma)`

- **Recibe:** el exceso, el suelo de ruido y gamma.
- **Devuelve:** señal en escala 0-255. Todo 0 si no hay nada por encima del ruido.
- **Cómo funciona:** resta el ruido (sin bajar de 0), divide por el percentil 99.5, recorta a [0, 1], aplica `x^gamma` y multiplica por 255.

### 3.5 RASA: reducción, cielo y señal

#### `Matrix reducir_2x2(const Matrix& raw)`

- **Recibe:** la matriz cruda.
- **Devuelve:** la media de cada bloque 2×2, de tamaño (alto/2) × (ancho/2). Si alto o ancho son impares, descarta la última fila o columna.

#### `double cielo_rasa(const Matrix& bloques, double fraccion_circulo)`

- **Recibe:** la rejilla reducida y la fracción del círculo.
- **Devuelve:** la mediana de los valores dentro del círculo.

#### `Matrix senal_rasa(const Matrix& raw, double fraccion_circulo)`

- **Recibe:** la matriz cruda y la fracción del círculo.
- **Devuelve:** la rejilla reducida menos el cielo, sin valores negativos y a cero fuera del círculo.

### 3.6 Suavizado

#### `std::vector<double> nucleo_gaussiano(double sigma)`

- **Recibe:** sigma.
- **Devuelve:** pesos de tamaño `2 × radio + 1`, normalizados a suma 1.
- **Cómo funciona:** `radio = int(4 × sigma + 0.5)`; para sigma 2, radio 8. Igual que `truncate = 4` de scipy.

#### `int indice_reflejado(int i, int n)`

- **Recibe:** un índice que puede salirse del rango y el tamaño `n`.
- **Devuelve:** un índice válido en [0, n), con el borde reflejado (modo `reflect` de scipy).

#### `Matrix gaussian_filter(const Matrix& in, double sigma)`

- **Recibe:** la matriz y sigma.
- **Devuelve:** la matriz suavizada, del mismo tamaño.
- **Cómo funciona:** convolución separable, primero por filas y después por columnas, con bordes reflejados.

### 3.7 Detección

#### `bool no_hay_haz(const Matrix& senal, double minimo)`

- **Recibe:** la señal y el mínimo de intensidad.
- **Devuelve:** `true` si el máximo de la señal suavizada es menor que `minimo`.

#### `struct Etiquetado`

| Campo | Descripción |
|---|---|
| `std::vector<int> etiqueta` | Etiqueta de cada píxel: 0 = fondo, 1..n = agrupaciones. |
| `std::vector<std::size_t> tamanos` | Número de píxeles de cada etiqueta. El índice 0 no se usa. |

#### `Etiquetado etiquetar_8_vecinos(const std::vector<bool>& mascara, int alto, int ancho)`

- **Recibe:** la máscara binaria, el alto y el ancho.
- **Devuelve:** etiquetas y tamaños de las componentes conectadas con 8 vecinos.
- **Cómo funciona:** recorre la imagen por filas; cada píxel sin etiquetar de la máscara inicia una nueva etiqueta y se expande con una pila (búsqueda en profundidad). Las etiquetas salen en orden de aparición, como en scipy.

#### `std::vector<Pixel> encontrar_mancha_mas_grande(const Matrix& senal, double sensibilidad_agrupacion)`

- **Recibe:** la señal y la sensibilidad.
- **Devuelve:** los píxeles de la agrupación más grande, o vacío si no hay ninguna.
- **Cómo funciona:**
  1. Suaviza la señal (sigma 2).
  2. Umbral = `(0.95 − 0.9 × sensibilidad) × máximo`.
  3. Etiqueta las agrupaciones conectadas.
  4. Elige la de mayor tamaño. En empate, la primera.
  5. Devuelve sus píxeles en orden de filas, con la intensidad relativa.

### 3.8 Extremos y punta

#### `std::pair<Pixel, Pixel> encontrar_extremos_de_mancha(const std::vector<Pixel>& pixeles)`

- **Recibe:** los píxeles de la agrupación.
- **Devuelve:** el par de extremos (A, B).
- **Cómo funciona:** desde el primer píxel busca el más lejano (A); desde A busca el más lejano (B). Usa distancia al cuadrado. En empate, gana el primero.

#### `double brillo_entorno(const Matrix& senal, int x, int y, int radio = 3)`

- **Recibe:** la señal, las coordenadas y el radio (3 por defecto).
- **Devuelve:** la media de la ventana cuadrada de `2 × radio + 1` píxeles centrada en (x, y), recortada a la imagen.

#### `std::pair<Pixel, Pixel> separar_punta_e_inicio(const std::pair<Pixel, Pixel>& extremos, const Matrix& senal)`

- **Recibe:** el par de extremos y la señal.
- **Devuelve:** `(punta, inicio)`. La punta es el extremo con más brillo alrededor. En empate, la punta es A.

#### `double a_imagen_completa_x(const Pixel& p)` / `double a_imagen_completa_y(const Pixel& p)`

- **Recibe:** un píxel de la rejilla de trabajo.
- **Devuelve:** `2 × x + 0.5` (o `2 × y + 0.5`). Es el centro del bloque 2×2 en la imagen original.

---

## 4. Cómo se usa

```cpp
#include "degoras/core/beam_detector.hpp"

degoras::core::beam::BeamDetector detector;          // parámetros por defecto del experimento
const auto punta = detector.detect(frame);           // frame: frame_source::Frame

if (punta) {
    // haz visto: punta->tip_x_px, punta->tip_y_px
} else {
    // no visto
}
```

---

## 5. Excepciones y condiciones de fallo

El código no lanza excepciones de forma explícita: no hay `throw` ni `.at()`. Sin embargo, no hay garantía absoluta de que nunca se lance nada:

- **`std::bad_alloc`:** cualquier `std::vector` puede lanzarla si falta memoria. Por eso `detect` no es `noexcept`.
- **Rangos vacíos (comportamiento indefinido, no excepción):** `no_hay_haz` y `encontrar_mancha_mas_grande` desreferencian `max_element` sin comprobar si el rango está vacío. Una señal vacía solo aparece con imágenes de una fila o una columna (por ejemplo, RASA con alto 1). No se ha probado con esos tamaños.
- **Mediana de un vector vacío:** devuelve 0. Si el círculo no tiene píxeles, `factor_cielo` es 0 y no se detecta nada. No hay fallo, pero el resultado es «sin haz».

Los casos de entrada no válida se resuelven devolviendo `std::nullopt`, no lanzando excepciones.

---

## 6. Diferencias con el Python

| Aspecto | Python | C++ |
|---|---|---|
| Precisión | `float32` en la carga | `double` en todo el cálculo |
| Patrón Bayer | Solo RGGB | RGGB, GRBG, GBRG, BGGR |
| Dimensiones impares (585MC) | Falla | `nullopt` |
| Cámara | Autodetección (`AUTO`) | `series->camera_id` |
| Salida | Punta e inicio | Solo la punta (`BeamDetection`) |
| Gaussiana | `scipy.ndimage.gaussian_filter` | Implementación propia equivalente |

---

## 7. Estado de la verificación

- Compilado con GCC 16.2 (UCRT64) y CMake.
- Comparado con el Python en 37 bancos (banco `asicap`, con RGGB y 800×600 / 3840×2160 según serie): decisión de `visto` y punta idénticas.
- Pendiente: validación frente a `ground_truth.json` y comparación con las Tablas 1 y 2 del experimento.
