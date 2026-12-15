# Detección del haz láser en imágenes sintéticas (RASA y 585MC)

## Índice

1. Objetivo
2. Las dos cámaras y sus imágenes
3. Pasos del detector
4. Parámetros
5. Funciones (cabeceras)
6. Cómo usar el detector
7. Limitaciones conocidas
8. Cómo generar el banco de pruebas

---

## 1. Objetivo

En el observatorio SFEL se apuntan dos cámaras al cielo, y en ambas puede aparecer un haz láser verde (532 nm) lanzado desde la estación. El objetivo es:

1. Detectar si hay haz en cada fotograma.
2. Si lo hay, localizar sus dos extremos: la punta (la parte más brillante, donde converge la luz) y el inicio (el extremo opuesto).
3. Devolver esas posiciones en píxeles de la imagen original.

El detector se valida contra series sintéticas generadas con `generar_sinteticas.py`, donde la posición real del haz se conoce de antemano (`ground_truth.json`).

---

## 2. Las dos cámaras y sus imágenes

### 2.1 RASA (ASI2600MM Pro, monocroma)

- Telescopio apuntador de campo amplio (RASA-8).
- Sensor monocromo: cada píxel guarda un nivel de gris, sin filtro de color.
- El haz aparece como un cono en perspectiva: nace ancho y tenue en un borde de la imagen y se estrecha hacia una punta brillante.
- La lente solo visualiza un cículo centrado en la imagen, fuera de este no hay señal.
- Cabecera ASICap: `Debayer Type = NONE`.

Qué se ve: un fondo negro con el haz y las estrellas por encima del cielo. Al restar el nivel del cielo, solo quedan el haz y las estrellas.

### 2.2 585MC (ASI585MC Pro, con color)

- Sensor en color con filtro Bayer RGGB: cada píxel solo ve rojo, verde o azul. ASICap guarda el mosaico en escala de grises (`Raw Format = ON`, `Debayer Type = RGGB`).
- Patrón del mosaico dentro de cada bloque 2×2: rojo en (fila par, columna par), verde en (fila par, columna impar) y (fila impar, columna par), azul en (fila impar, columna impar).
- El cielo tiene tono: en las pruebas el rojo está al 1,06, el verde al 1,00 y el azul al 1,48 de su nivel base. Por eso el verde del cielo es menor que la media de rojo y azul.
- La lente solo visualiza un cículo centrado en la imagen, fuera de este no hay señal.
- Las estrellas son blancas: aportan prácticamente lo mismo a R, G y B.

Qué se ve: en el mosaico en gris, un patrón de cuadrados de cuatro píxeles. Al interpretarlo en color, el cielo tiene tinte azulado y el haz destaca en verde.

### 2.3 Lo que distingue a una de la otra

| | RASA | 585MC |
|---|---|---|
| Color | No | Sí (mosaico RGGB) |
| Forma del haz (en las pruebas) | Cono con punta brillante | Segmento de brillo uniforme |
| Cielo | Nivel gris único | Tono distinto por canal |
| Cómo se separa el haz del fondo | Restando el cielo | Comparando el verde con el blanco y el cielo |

---

## 3. Pasos del detector

El detector trabaja en la **rejilla reducida**: cada bloque 2×2 de la imagen original se convierte en un único píxel. Así el mosaico de la 585MC y la imagen gris de la RASA quedan en la misma rejilla, y los pasos 2 a 6 son comunes a ambas.

### Paso 0. Decidir el tipo de cámara

Solo si el tipo es `AUTO`.

1. Se toman las cuatro posiciones del bloque 2×2 (0,0), (0,1), (1,0) y (1,1) dentro del círculo.
2. De cada posición se calcula la mediana.
3. Se mide la separación relativa: (máximo − mínimo) / media.
4. Si la separación supera 0,05, la imagen tiene color y se trata como 585MC. Si no, es RASA.

Las medianas evitan que las estrellas alteren el resultado.

### Paso 1A. Caso 585MC: quedarse con el verde de verdad

1. **Separar el mosaico.** Rojo = posición (par, par). Verde = media de (par, impar) y (impar, par). Azul = posición (impar, impar). Cada plano tiene la mitad de tamaño.
2. **Máscara del círculo.** Se calcula sobre la rejilla reducida para que coincida con la de la imagen original.
3. **Referencia.** Se calcula la media de rojo y azul: referencia = (R + B) / 2. Es lo que daría un objeto blanco.
4. **Tono del cielo.** k = mediana(G) / mediana(referencia), dentro del círculo. Con un cielo neutro, k vale 1. Con el tinte de la 585MC vale algo menos que 1.
5. **Exceso de verde.** exceso = G − k · referencia. Un blanco da un valor cercano a cero. Un verde da un valor positivo.
6. **Umbral relativo.** Se calcula el exceso en proporción a la referencia y se conserva solo si supera `umbral_verde` (0,35 por defecto: G debe superar al blanco esperado en al menos un 35 %). Lo que no supera el umbral se pone a cero.
7. **Fuera del círculo** la señal es cero.

Resultado: una imagen en la que solo queda el verde que no se explica por blanco ni por cielo.

### Paso 1B. Caso 585MC: realzar lo que queda

Un haz débil podría quedar casi a cero tras el umbral. Para que no desaparezca:

1. Se resta `umbral_ruido` (11,5 ADU por defecto), que actúa como suelo de ruido, y se pone a cero lo que quede negativo.
2. Se divide entre el percentil 99,5 de lo que queda. Así el haz más fuerte queda cerca de 1, y el percentil evita que un píxel aislado fije la escala.
3. Se aplica `gamma` (0,2 por defecto). Con un exponente menor que 1, los valores bajos suben mucho.
4. Se escala a 0–255.

### Paso 1A'. Caso RASA: imagen gris menos cielo

En una RASA no hay verde que separar, así que se omiten los pasos 1A y 1B:

1. **Reducir 2×2.** Cada bloque se promedia. Así la rejilla coincide con la de la 585MC.
2. **Nivel del cielo.** Mediana de la rejilla reducida dentro del círculo. La mediana no se deja arrastrar por las estrellas ni por el haz.
3. **Señal.** Cada celda menos el cielo, sin valores negativos.
4. **Fuera del círculo** la señal es cero.

No hay realce ni umbral de ruido: la señal está en ADU reales por encima del cielo. Por eso el mínimo del paso 2 es `minimo_adu_rasa` y no `minimo_adu`.

### Paso 2. ¿Hay haz?

1. Se suaviza la señal con un filtro gaussiano de sigma 2. Un haz real es una zona continua y se mantiene; el ruido de píxeles sueltos se aplana.
2. Si el máximo de la señal suavizada es menor que el mínimo, se considera que no hay haz y el detector devuelve `False`.
   - 585MC: mínimo en escala 0–255 (`minimo_adu`, 60 por defecto).
   - RASA: mínimo en ADU (`minimo_adu_rasa`, 10 por defecto).

### Paso 3. La agrupación más grande

1. Se calcula la fracción del máximo que hace falta para entrar en la agrupación: `fraccion = 0,95 − 0,9 · sensibilidad`. Con la sensibilidad por defecto (0,88) la fracción es unos 0,16.
2. Se marcan los píxeles de la señal suavizada que superan esa fracción del máximo.
3. Se agrupan los píxeles conectados (incluyendo diagonales).
4. Se elige la agrupación con más píxeles.

Cada píxel de la agrupación guarda su intensidad relativa (0 a 1) y sus coordenadas en la rejilla reducida.

**Riesgo en la RASA:** una estrella muy brillante puede ser una agrupación más grande que el haz. La sensibilidad y el mínimo sirven para contenerlo.

### Paso 4. Los dos extremos

Se buscan los dos píxeles de la agrupación más alejados entre sí, en dos pasadas:

1. Desde un píxel cualquiera se busca el más lejano: A.
2. Desde A se busca el más lejano: B.

Para formas alargadas como un haz, A y B son los extremos.

### Paso 5. Cuál es la punta

1. Para cada extremo se calcula el brillo medio de un cuadrado de 7 × 7 píxeles centrado en él.
2. La punta es el extremo con mayor brillo medio. El otro es el inicio.

Se usa un entorno y no un solo píxel para que el ruido de un píxel no decida.

**Limitación en la 585MC:** el segmento tiene brillo uniforme, así que el brillo no dice cuál extremo es la punta. El orden es arbitrario en ese caso, y los tests comparan los extremos sin orden.

### Paso 6. Volver a la imagen original

Un píxel reducido (x, y) corresponde al bloque 2×2 de la imagen original que empieza en (2x, 2y). Su centro está en:

- x_original = 2 · x + 0,5
- y_original = 2 · y + 0,5

Estas son las coordenadas que devuelve el detector.

### Visualización

`dibujar_haz_sobre_gris` (RASA) y `dibujar_haz_sobre_color` (585MC) muestran la imagen con la punta en verde y el inicio en rojo. Solo sirven para revisar visualmente el resultado.

---

## 4. Parámetros

| Parámetro | Valor por defecto | Caso | Qué controla |
|---|---|---|---|
| `umbral_verde` | 0,35 | 585MC | Proporción mínima de verde sobre el blanco esperado |
| `umbral_ruido` | 11,5 | 585MC | ADU que se restan antes del realce |
| `gamma` | 0,20 | 585MC | Potencia del realce; menor sube más los valores bajos |
| `minimo_adu` | 60,0 | 585MC | Intensidad mínima (escala 0–255) para considerar que hay haz |
| `minimo_adu_rasa` | 10,0 | RASA | Intensidad mínima en ADU sobre el cielo |
| `fraccion_circulo` | 0,85 | Ambas | Radio del círculo de la lente (0 = sin círculo, 1 = máximo) |
| `sensibilidad_agrupacion` | 0,88 | Ambas | Cuántos píxeles entran en la agrupación (0 a 1) |

Los parámetros de la RASA y de la 585MC son independientes. En la RASA no afectan `umbral_verde`, `umbral_ruido` ni `gamma`, y en la 585MC no afecta `minimo_adu_rasa`.

---

## 2.4 Resultados de medición

Las mediciones se han realizado sobre las series sintéticas de prueba, solo en los fotogramas con haz real en los que el detector ha encontrado una agrupación. Para cada fotograma se han calculado dos magnitudes:

- **Error de localización de la punta:** distancia euclídea, en píxeles de la imagen original, entre la punta detectada (el extremo más brillante del haz) y la punta real del fichero `ground_truth.json`.
- **Error angular:** ángulo, en grados, entre la recta definida por la punta y el extremo real del haz y la recta definida por la punta y el inicio detectados. Se mide entre rectas, sin tener en cuenta el sentido, por lo que el valor va de 0° a 90°.

En la 585MC el brillo del segmento es uniforme, de modo que la punta real no puede identificarse a partir de la imagen. Por ello, para este tipo de cámara se toma la asignación de extremos que minimiza el error de localización.

Los resultados obtenidos son los siguientes:

**Cámara 585MC (ASI585MC, mosaico RGGB)**

- Fotogramas medidos: 40
- Error medio de localización de la punta: 32,76 px
- Error máximo de localización de la punta: 125,55 px
- Error angular medio: 1,23°
- Error angular máximo: 3,67°

**Cámara RASA (ASI2600MM, monocroma)**

- Fotogramas medidos: 16
- Error medio de localización de la punta: 5,45 px
- Error máximo de localización de la punta: 6,62 px
- Error angular medio: 6,64°
- Error angular máximo: 12,77°

Los valores muestran que la RASA localiza la punta con una precisión de unos 5 a 7 píxeles, pero su orientación presenta un error angular mayor, de hasta 12,8°. En la 585MC la orientación es más precisa, con errores de hasta 3,7°, aunque la localización de la punta puede desviarse más de 120 píxeles en algunos fotogramas. Esa diferencia se explica por la naturaleza de cada haz: el cono de la RASA tiene un extremo claramente más brillante, mientras que el segmento de la 585MC no permite distinguir la punta por el brillo.

## 5. Funciones

Todas las funciones están en `deteccion_haz.py`. Las que empiezan por `dibujar_` solo muestran imágenes.

### 5.1 Carga y utilidades

```python
def mascara_circular(alto, ancho, fraccion=1.0) -> np.ndarray
```
- **Recibe:** alto y ancho de la imagen; `fraccion` en [0, 1].
- **Devuelve:** matriz booleana, True dentro del círculo.
- **Hace:** círculo centrado en la imagen, con radio `fraccion` × (lado menor / 2). Con `fraccion = 0` devuelve todo True.

```python
def cargar_imagen_gris(ruta, fraccion_circulo=1.0) -> np.ndarray
```
- **Recibe:** ruta a un PNG; `fraccion_circulo`.
- **Devuelve:** matriz float32 con valores de 0 a 255.
- **Hace:** convierte el PNG a escala de grises y pone a cero lo que queda fuera del círculo.

```python
def mostrar_en_gris(imagen, titulo="imagen") -> None
```
- **Recibe:** matriz 2D y un título.
- **Devuelve:** nada; abre una ventana.
- **Hace:** muestra la matriz en escala de grises con barra de colores.

```python
def convertir_mosaico_a_color(raw) -> np.ndarray
```
- **Recibe:** mosaico RGGB en escala de grises.
- **Devuelve:** imagen RGB de la mitad de tamaño, valores entre 0 y 1.
- **Hace:** reparte cada bloque 2×2 en rojo, verde (media de dos) y azul.

### 5.2 Paso 1 (585MC)

```python
def calcular_verde_de_mas(raw, umbral=0.10, fraccion_circulo=1.0) -> np.ndarray
```
- **Recibe:** mosaico RGGB; `umbral` (proporción mínima de verde); `fraccion_circulo`.
- **Devuelve:** matriz de la mitad de tamaño con el exceso de verde, cero donde no supera el umbral.
- **Hace:** calcula el tono del cielo k y el exceso G − k · (R + B) / 2, y pone a cero lo que no supera el umbral relativo.

```python
def realzar_verde(exceso, umbral_ruido=0.0, percentil=99.5, gamma=0.5) -> np.ndarray
```
- **Recibe:** matriz de exceso; `umbral_ruido`; `percentil`; `gamma`.
- **Devuelve:** matriz entre 0 y 255.
- **Hace:** resta el ruido, normaliza por el percentil y aplica la potencia gamma.

### 5.3 Paso 2

```python
def no_hay_haz(senal, minimo_adu=10.0, sigma=2.0) -> bool
```
- **Recibe:** señal; mínimo de intensidad; sigma del suavizado.
- **Devuelve:** True si no hay haz, False si puede haberlo.
- **Hace:** suaviza y compara el máximo con el mínimo.

### 5.4 Paso 3

```python
def encontrar_mancha_mas_grande(senal, sensibilidad_agrupacion=0.5, sigma=2.0) -> list[Pixel]
```
- **Recibe:** señal; sensibilidad (0 a 1); sigma del suavizado.
- **Devuelve:** lista de `Pixel(intensidad, x, y)` de la agrupación más grande, en la rejilla reducida.
- **Hace:** umbraliza la señal suavizada con la fracción que indica la sensibilidad, etiqueta las agrupaciones conectadas y elige la mayor.

### 5.5 Paso 4

```python
def encontrar_extremos_de_mancha(pixeles) -> tuple[Pixel, Pixel]
```
- **Recibe:** lista de `Pixel` de una agrupación.
- **Devuelve:** los dos píxeles más alejados entre sí.
- **Hace:** dos pasadas de búsqueda del más lejano.

### 5.6 Paso 5

```python
def brillo_entorno(senal, x, y, radio=3) -> float
```
- **Recibe:** señal; coordenadas (x, y); radio del entorno.
- **Devuelve:** brillo medio del cuadrado de (2·radio + 1) píxeles centrado en (x, y).
- **Hace:** recorta el entorno respetando los bordes y calcula la media.

```python
def separar_punta_e_inicio(extremos, senal, radio=3) -> tuple[Pixel, Pixel]
```
- **Recibe:** los dos extremos; señal; radio del entorno.
- **Devuelve:** (punta, inicio). La punta tiene el entorno más brillante.
- **Hace:** compara `brillo_entorno` de cada extremo.

### 5.7 Paso 6

```python
def convertir_a_imagen_completa(punta, inicio) -> dict
```
- **Recibe:** punta e inicio en la rejilla reducida.
- **Devuelve:** `{'punta': {'x', 'y'}, 'inicio': {'x', 'y'}}` en la imagen original.
- **Hace:** aplica x → 2x + 0,5 e y → 2y + 0,5.

### 5.8 Dibujado

```python
def dibujar_haz_sobre_color(raw, punta_reducida, inicio_reducido) -> None
```
- **Recibe:** mosaico original; punta e inicio en la rejilla reducida.
- **Devuelve:** nada; abre una ventana.
- **Hace:** muestra el mosaico en color con la punta en verde y el inicio en rojo.

```python
def dibujar_haz_sobre_gris(imagen_reducida, punta_reducida, inicio_reducido) -> None
```
- **Recibe:** señal reducida; punta e inicio en la rejilla reducida.
- **Devuelve:** nada; abre una ventana.
- **Hace:** muestra la señal en gris con la punta en verde limón y el inicio en rojo.

### 5.9 Tipo de cámara y RASA

```python
def detectar_tipo_camara(raw, fraccion_circulo=1.0, umbral_color=0.05) -> TipoCamara
```
- **Recibe:** imagen original cargada; `fraccion_circulo`; umbral de separación.
- **Devuelve:** `TipoCamara.MC585` o `TipoCamara.RASA`.
- **Hace:** compara las medianas de las cuatro posiciones del bloque 2×2 dentro del círculo.

```python
def reducir_2x2(raw) -> np.ndarray
```
- **Recibe:** imagen original.
- **Devuelve:** matriz de la mitad de tamaño, promedio de cada bloque 2×2.
- **Hace:** descarta la última fila o columna si el tamaño es impar, y promedia.

```python
def cielo_rasa(raw, fraccion_circulo=1.0) -> float
```
- **Recibe:** imagen original; `fraccion_circulo`.
- **Devuelve:** nivel del cielo en ADU.
- **Hace:** mediana de la rejilla reducida dentro del círculo.

```python
def senal_rasa(raw, fraccion_circulo=1.0) -> np.ndarray
```
- **Recibe:** imagen original; `fraccion_circulo`.
- **Devuelve:** señal reducida sin valores negativos, cero fuera del círculo.
- **Hace:** reduce 2×2, resta el cielo y limpia el exterior.

```python
def resolver_tipo(raw, tipo, fraccion_circulo=1.0) -> TipoCamara
```
- **Recibe:** imagen original; `tipo` (enum o texto); `fraccion_circulo`.
- **Devuelve:** `TipoCamara.RASA` o `TipoCamara.MC585`.
- **Hace:** convierte el texto a enum y, si es AUTO, llama a `detectar_tipo_camara`.

### 5.10 Orquestación

```python
def ejecutar_pipeline(raw, parametros, tipo=TipoCamara.AUTO) -> tuple
```
- **Recibe:** imagen original cargada; diccionario de parámetros; tipo de cámara.
- **Devuelve:** `(senal, punta, inicio)`. Punta e inicio en la rejilla reducida, o `None` si no hay haz.
- **Hace:** ejecuta los pasos 1 a 5 según el tipo. Es la única implementación del detector.

```python
def detectar_haz_verde(ruta_imagen, tipo=TipoCamara.AUTO, **parametros) -> tuple | bool
```
- **Recibe:** ruta a un PNG; tipo; parámetros con nombre (los que no se pasen toman `PARAMETROS_DEFECTO`).
- **Devuelve:** `(punta, inicio)` en píxeles de la imagen original, cada uno como `{'x', 'y'}`, o `False` si no hay haz.
- **Hace:** carga la imagen, ejecuta `ejecutar_pipeline` y convierte las coordenadas al final.

---

## 6. Cómo usar el detector

Desde `prototypes/python/`:

```python
from deteccion_haz import detectar_haz_verde, TipoCamara

resultado = detectar_haz_verde("pruebas/rasa/haz_fuerte/s102/0000.png")
if resultado is False:
    print("Sin haz")
else:
    punta, inicio = resultado
    print(punta, inicio)
```

Por defecto el tipo es `AUTO`. Para forzarlo:

```python
resultado = detectar_haz_verde(ruta, tipo=TipoCamara.MC585)
```

Para cambiar un parámetro en una llamada concreta:

```python
resultado = detectar_haz_verde(ruta, minimo_adu_rasa=15.0)
```

Los programas que usan el detector son:

- `test.py`: recorre las series de prueba de ambas cámaras y compara con `ground_truth.json`.
- `visualizador.py`: ventana interactiva con deslizadores para los parámetros.
- `deteccion_haz.py` (ejecución directa): recorrido paso a paso con gráficas.

## 7. Limitaciones conocidas

- Los parámetros están ajustados sobre las series sintéticas. Con datos reales, habrá que revisarlos.
- En la RASA, una estrella brillante puede confundirse con el haz si es mayor que él.
- En la 585MC, el orden de la punta y el inicio no se puede deducir solo de la imagen, porque el segmento tiene brillo uniforme.
- La RASA se trabaja a media resolución, lo que reduce el detalle del cono (FWHM de unos 1,4 píxeles originales).


## 8. Cómo generar el banco de pruebas

Todos los comandos siguientes deben ejecutarse desde `s:\workspace\prototypes\python` (por ejemplo, en PowerShell tras situarte en ese directorio). Cada nivel de SNR guarda su banco en una carpeta distinta dentro de `deteccion_haz`:

- **SNR 25:** `s:\workspace\prototypes\python\deteccion_haz\pruebas_srn25`
- **SNR 45:** `s:\workspace\prototypes\python\deteccion_haz\pruebas_srn45`
- **SNR 80:** `s:\workspace\prototypes\python\deteccion_haz\pruebas_srn80`

### SNR 25

```powershell
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --seed 1 --out-dir deteccion_haz\pruebas_srn25\585mc\sin_haz\s1
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 25 --seed 2 --out-dir deteccion_haz\pruebas_srn25\585mc\haz_base\s2
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 25 --beam-prob 0.6 --seed 7 --out-dir deteccion_haz\pruebas_srn25\585mc\intermitente\s7
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --beam-style line --laser-snr 25 --seed 8 --out-dir deteccion_haz\pruebas_srn25\585mc\linea\s8
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 25 --saturate --seed 9 --out-dir deteccion_haz\pruebas_srn25\585mc\estrella_saturada\s9
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 25 --no-field-stop --sky-bg 3 --seed 10 --out-dir deteccion_haz\pruebas_srn25\585mc\noche_oscura\s10
python generar_sinteticas.py --camera 585MC --num-frames 3 --laser-beam --laser-snr 25 --seed 11 --out-dir deteccion_haz\pruebas_srn25\585mc\completa\s11
python generar_sinteticas.py --camera RASA --num-frames 10 --width 800 --height 600 --seed 101 --out-dir deteccion_haz\pruebas_srn25\rasa\sin_haz\s101
python generar_sinteticas.py --camera RASA --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 25 --seed 102 --out-dir deteccion_haz\pruebas_srn25\rasa\haz_base\s102
python generar_sinteticas.py --camera RASA --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 25 --beam-prob 0.6 --seed 104 --out-dir deteccion_haz\pruebas_srn25\rasa\intermitente\s104
python generar_sinteticas.py --camera RASA --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 25 --saturate --seed 109 --out-dir deteccion_haz\pruebas_srn25\rasa\estrella_saturada\s109
python generar_sinteticas.py --camera RASA --num-frames 3 --laser-beam --laser-snr 25 --seed 111 --out-dir deteccion_haz\pruebas_srn25\rasa\completa\s111
```

### SNR 45

```
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --seed 1 --out-dir deteccion_haz\pruebas_srn45\585mc\sin_haz\s1
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 45 --seed 2 --out-dir deteccion_haz\pruebas_srn45\585mc\haz_base\s2
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 45 --beam-prob 0.6 --seed 7 --out-dir deteccion_haz\pruebas_srn45\585mc\intermitente\s7
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --beam-style line --laser-snr 45 --seed 8 --out-dir deteccion_haz\pruebas_srn45\585mc\linea\s8
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 45 --saturate --seed 9 --out-dir deteccion_haz\pruebas_srn45\585mc\estrella_saturada\s9
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 45 --no-field-stop --sky-bg 3 --seed 10 --out-dir deteccion_haz\pruebas_srn45\585mc\noche_oscura\s10
python generar_sinteticas.py --camera 585MC --num-frames 3 --laser-beam --laser-snr 45 --seed 11 --out-dir deteccion_haz\pruebas_srn45\585mc\completa\s11
python generar_sinteticas.py --camera RASA --num-frames 10 --width 800 --height 600 --seed 101 --out-dir deteccion_haz\pruebas_srn45\rasa\sin_haz\s101
python generar_sinteticas.py --camera RASA --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 45 --seed 102 --out-dir deteccion_haz\pruebas_srn45\rasa\haz_base\s102
python generar_sinteticas.py --camera RASA --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 45 --beam-prob 0.6 --seed 104 --out-dir deteccion_haz\pruebas_srn45\rasa\intermitente\s104
python generar_sinteticas.py --camera RASA --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 45 --saturate --seed 109 --out-dir deteccion_haz\pruebas_srn45\rasa\estrella_saturada\s109
python generar_sinteticas.py --camera RASA --num-frames 3 --laser-beam --laser-snr 45 --seed 111 --out-dir deteccion_haz\pruebas_srn45\rasa\completa\s111
```

### SNR 80

```
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --seed 1 --out-dir deteccion_haz\pruebas_srn80\585mc\sin_haz\s1
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 80 --seed 2 --out-dir deteccion_haz\pruebas_srn80\585mc\haz_base\s2
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 80 --beam-prob 0.6 --seed 7 --out-dir deteccion_haz\pruebas_srn80\585mc\intermitente\s7
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --beam-style line --laser-snr 80 --seed 8 --out-dir deteccion_haz\pruebas_srn80\585mc\linea\s8
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 80 --saturate --seed 9 --out-dir deteccion_haz\pruebas_srn80\585mc\estrella_saturada\s9
python generar_sinteticas.py --camera 585MC --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 80 --no-field-stop --sky-bg 3 --seed 10 --out-dir deteccion_haz\pruebas_srn80\585mc\noche_oscura\s10
python generar_sinteticas.py --camera 585MC --num-frames 3 --laser-beam --laser-snr 80 --seed 11 --out-dir deteccion_haz\pruebas_srn80\585mc\completa\s11
python generar_sinteticas.py --camera RASA --num-frames 10 --width 800 --height 600 --seed 101 --out-dir deteccion_haz\pruebas_srn80\rasa\sin_haz\s101
python generar_sinteticas.py --camera RASA --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 80 --seed 102 --out-dir deteccion_haz\pruebas_srn80\rasa\haz_base\s102
python generar_sinteticas.py --camera RASA --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 80 --beam-prob 0.6 --seed 104 --out-dir deteccion_haz\pruebas_srn80\rasa\intermitente\s104
python generar_sinteticas.py --camera RASA --num-frames 10 --width 800 --height 600 --laser-beam --laser-snr 80 --saturate --seed 109 --out-dir deteccion_haz\pruebas_srn80\rasa\estrella_saturada\s109
python generar_sinteticas.py --camera RASA --num-frames 3 --laser-beam --laser-snr 80 --seed 111 --out-dir deteccion_haz\pruebas_srn80\rasa\completa\s111
```

Para ejecutar los tests ya implementados en test.py, se debe seleccionar el snr sobre el que se va a llevar a cabo, ya que no se hacen los tests sobre las 3 carpetas de forma simultánea.

Para ello hay un fragmento de código en test.py donde se indica la carpeta a testear:

```
CARPETAS_PRUEBAS = {
    Path("pruebas_srn45/585mc"): TipoCamara.MC585,
    Path("pruebas_srn45/rasa"): TipoCamara.RASA,
}
```

Ahí deben especificarse las carpetas de 585mc y RASA sobre las que ejecutar la batería de pruebas.