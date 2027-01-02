# Modo satélite en C++: ¿iguala al prototipo?

- **Fecha:** 2027-01-02 · **Autor:** Francisco Ramón Sáez Isnard · **Issue:** 20 (#44)
- **Estado:** medido. El C++ cumple la tabla de aceptación.
- **Pregunta:** ¿reproduce el detector de satélite en C++ (`libs/core`) el prototipo de Python, y con qué coste por
  fotograma?
- **Resultado esperado:** los márgenes de la tabla siguiente. Salen de las cifras del prototipo
  ([registro del 26/12](2026-12-26_deteccion_satelite.md), E9, E11 y E14) más una holgura propuesta por nosotros. Se
  fijan hoy, antes de pasar las baterías. Ya se habían hecho comparaciones de desarrollo: tests con escenas pequeñas y
  unas pocas series a tamaño real (14 en la 585MC, 168 fotogramas, sin discrepancias).

| Medida (detector, con la regla de confirmación del prototipo) | Prototipo | Se acepta |
|---|---|---|
| RASA, 255 series (E9): detección | 72,7 % | a 2 puntos o menos |
| RASA, 255 series (E9): falsas alarmas | 0,0 % | 0,5 % o menos |
| 585MC, color de haz fijo, 270 series (E14): detección | 90,9 % | a 2 puntos o menos |
| 585MC, color de haz fijo, 270 series (E14): falsas alarmas | 0,0 % (1 en 4.860 fotogramas) | 0,5 % o menos |
| 585MC, color de haz variable, 270 series (E14): detección | 89,6 % | a 2 puntos o menos |
| 585MC, color de haz variable, 270 series (E14): falsas alarmas | 0,0 % | 0,5 % o menos |
| RASA, error mediano, satélite quieto y sin haz (E11) | 0,12 px | 0,15 px o menos |
| 585MC, error mediano, satélite quieto y sin haz (E11) | 0,41 px | 0,50 px o menos |
| Misma decisión que el prototipo, por fotograma | — | 98 % o más |
| Coste por fotograma con haz, sin lectura: RASA / 585MC (E11) | 562 / 966 ms | objetivo: 100 ms |

El coste es un objetivo, no una condición: si no se llega, se publica la cifra y se explica.

**Misma decisión.** En un fotograma, el C++ y el prototipo toman la misma decisión si:

- los dos quedan sin candidata, o
- los dos dan candidata y sus posiciones distan 0,5 px o menos (RASA) o 2 px o menos (585MC).

«Candidata» es una posición medida en ese fotograma: `found` en C++ y `medida_nueva` en el prototipo. Un último valor
conservado no cuenta.

## Técnica

Son los dos métodos elegidos en el registro del 26/12, sin cambiar el algoritmo. `SatelliteDetector` elige uno según la
imagen:

- **Monocroma → RASA** (`satelite_orientado.py`). Busca objetos compactos en la mediana temporal, después de quitar el
  haz. Al adquirir, da preferencia a un objeto en la punta del haz.
- **Mosaico Bayer → 585MC** (`satelite_585.py`, `colores`). Separa la luz blanca del satélite de la verde del láser. El
  color del láser se estima en cada fotograma.
- **Centroide, en las dos:** técnica `ventana`, sobre el fotograma actual. Si la medida es dudosa, no hay candidata.

Solo se ha pasado a C++ lo elegido. Los umbrales están en la misma escala de 0 a 255 que en Python. El uso y la
configuración están en el [README de `core`](../../libs/core/README.md).

### Dos reglas de confirmación

El prototipo decide él mismo cuándo un objeto está confirmado o perdido. En el producto lo decide la máquina de estados
([estados.md](../diseno/estados.md) §4). Las dos reglas son distintas:

| | Aciertos para confirmar | Fallos seguidos para perder |
|---|---|---|
| Prototipo, RASA | 3 | 5 |
| Prototipo, 585MC | 3 | 1: con un fotograma sin mancha válida empieza de cero |
| Máquina de estados, modo satélite | M = 5 | N = 10 |

Tampoco cuenta igual un centroide dudoso. Para el prototipo el objeto sigue a la vista; para la máquina es un fotograma
sin candidata, es decir, un fallo.

Por eso se miden las dos cosas:

1. **El detector solo, con la regla del prototipo** (3/5 en la RASA). Es lo único comparable con las cifras del 26/12: si
   cambia algo, es por el paso a C++. Es lo que se acepta o no con la tabla de arriba.
2. **El pipeline completo, con M = 5 y N = 10.** Es lo que verá el operador. Confirma más tarde y aguanta más fallos, así
   que su detección no tiene por qué coincidir con la del prototipo. No tiene margen de aceptación.

Las dos reglas además se cruzan. En la RASA, tras 5 fallos el detector vuelve a buscar en toda la zona, pero la máquina
no da el blanco por perdido hasta 10. Entre medias puede llegarle otro objeto sin haber pasado por `Lost`. Por eso el
pipeline se mide en la RASA con `gate_misses` 5 y 10. En la 585MC pasa lo mismo tras un solo fallo, y ese número no se
puede configurar. Qué debe hacerse si aparece otro objeto es la [pregunta 15 al ROA](../preguntas.md).

## Parámetros

Los del prototipo. Son los valores por defecto de `SatelliteConfig`.

| Parámetro | RASA | 585MC |
|---|---|---|
| Fotogramas de la mediana temporal | 5 (detecta desde 3) | 3 |
| SNR mínima de una mancha | 5; dentro del haz, 7 | 5 |
| SNR mínima para ver el haz | — | 6 |
| Puerta de seguimiento | 8 px | 6 px de trabajo (48 px del fotograma) |
| Preferencia por la punta del haz | 15 px | — |
| Centro de búsqueda | (3060, 2110) del sensor, radio 250 px | centro del diafragma de campo |
| Color del láser (R/G, B/G) | — | estimado; si no se puede, 0,10 y 0,20 |
| Aviso de maniobra | activado | no tiene |

| Medida | Valor |
|---|---|
| Tipo de compilación | Release |
| Toolchain | ucrt64 y clang64 |
| Máquina de estados, para el pipeline | `Params::defaults(Mode::Satellite)`: M = 5, N = 10 |
| `gate_misses` (RASA) | 5, el del prototipo; en el pipeline, también 10 |

## Datos usados

Las mismas series sintéticas que en el registro del 26/12, con el mismo generador y las mismas semillas. Python y C++
procesan las mismas imágenes.

| Batería | Cámara | Series | Semillas | Fotogramas puntuados |
|---|---|---|---|---|
| E9, con estrellas visibles | RASA | 255 de 16 fotogramas | 31, 32 y 33 | 8 a 15 |
| E14, color de haz fijo | 585MC | 270 de 30 fotogramas | 102, 1 y 2 | 12 a 29 |
| E14, color de haz variable | 585MC | 270 de 30 fotogramas | 102, 1 y 2 | 12 a 29 |
| E11, satélite quieto, sin haz y sin saturar | las dos | 12 de 20 fotogramas por cámara | 1, 2 y 3 | 8 a 19 |

Los tests de CTest usan escenas pequeñas y las muestras de `tests/data/sinteticas`. Sus valores esperados salen del
prototipo y están en `tests/data/satelite`.

## Métrica

- **Detección, falsas alarmas y error de centroide:** como en el [apartado 4 del registro del
  26/12](2026-12-26_deteccion_satelite.md#4-cómo-son-las-sintéticas). Un acierto está a 3 px o menos en la RASA y a 10 px
  o menos en la 585MC (15 px en E11).
- **Misma decisión:** porcentaje de fotogramas que cumplen la definición de arriba, por cámara. El margen se aplica a
  todos los fotogramas. Como en muchos no hay candidata en ninguno de los dos, se da también la cifra de los fotogramas en
  que la da al menos uno.
- **Maniobras falsas:** veces que el detector avisa de maniobra. En estas series no hay ninguna, así que todas son falsas.
- **Coste:** milisegundos de la llamada a `detect`. No incluye leer ni decodificar el PNG.

## Resultado

### Detector, con la regla del prototipo

| Caso | Prototipo (26/12) | Python, hoy | C++ | ¿Dentro del margen? |
|---|---|---|---|---|
| RASA (E9): detección | 72,7 % | 72,7 % | 72,7 % | sí |
| RASA (E9): falsas alarmas | 0,0 % | 0,0 % (0) | 0,0 % (0 de 2.040) | sí |
| 585MC, haz fijo: detección | 90,9 % | 90,9 % | 90,9 % | sí |
| 585MC, haz fijo: falsas alarmas | 0,0 % | 0,02 % (1) | 0,02 % (1 de 4.860) | sí |
| 585MC, haz variable: detección | 89,6 % | 89,6 % | 89,6 % | sí |
| 585MC, haz variable: falsas alarmas | 0,0 % | 0,0 % (0) | 0,0 % (0 de 4.860) | sí |
| RASA: error mediano, quieto y sin haz | 0,12 px | 0,125 px | 0,125 px | sí |
| 585MC: error mediano, quieto y sin haz | 0,41 px | 0,412 px | 0,412 px | sí |
| RASA: misma decisión (4.320 fotogramas) | — | — | 100,00 % | sí |
| 585MC: misma decisión (16.440 fotogramas) | — | — | 100,00 % | sí |

Donde los dos dan candidata (2.330 fotogramas en la RASA y 11.695 en la 585MC), la distancia máxima entre posiciones es
0,001 px y 0,003 px.

### Por posición del haz

Detección del C++, en %. La de Python es la misma en todas las celdas.

| Batería | Sin haz | Lejos | Cerca | Dentro | En la punta |
|---|---|---|---|---|---|
| RASA (E9) | 99,0 | 100,0 | 97,9 | 70,6 | 15,9 |
| 585MC, haz fijo | 96,3 | 97,2 | 95,7 | 82,2 | 83,1 |
| 585MC, haz variable (E14) | 96,3 | 96,2 | 95,6 | 79,6 | 80,5 |

### Pipeline, con M = 5 y N = 10

| Caso | Detección | Falsas alarmas | Maniobras falsas | Entradas en `Unstable` o `Lost` |
|---|---|---|---|---|
| RASA (E9), `gate_misses` = 5 | 69,6 % | 0,0 % (0) | 0 | 0 |
| RASA (E9), `gate_misses` = 10 | 69,6 % | 0,0 % (0) | 0 | 0 |
| 585MC, haz fijo | 89,7 % | 0,0 % (0) | no tiene aviso | 0 |
| 585MC, haz variable | 88,7 % | 0,02 % (1) | no tiene aviso | 0 |

## Comparación con lo esperado

- **El paso a C++ no cambia las decisiones.** Detección y falsas alarmas son las del prototipo, y no hay ningún fotograma
  con decisión distinta.
- **El pipeline detecta algo menos que el detector solo:** 69,6 % frente a 72,7 % en la RASA, y 89,7 % y 88,7 % frente a
  90,9 % y 89,6 % en la 585MC. Es lo esperable si confirma con 5 aciertos en vez de 3, aunque no se ha desglosado
  fotograma a fotograma.
- **`gate_misses` 5 o 10 da lo mismo** en estas series. No permiten decidir entre los dos valores.
- **El punto débil es la RASA con el satélite en la punta del haz** (15,9 %). Es igual en Python: viene del método.
- **El coste queda por debajo del objetivo** de 100 ms en las dos cámaras.

## Coste por fotograma

Mediana por fotograma, sin la lectura.

| Cámara | Haz | Prototipo (E11) | C++, ucrt64 | C++, clang64 |
|---|---|---|---|---|
| RASA | sin | 470 ms | 42 ms | 43 ms |
| RASA | con | 562 ms | 52 ms | 54 ms |
| 585MC | sin | 952 ms | 21 ms | 21 ms |
| 585MC | con | 966 ms | 28 ms | 25 ms |

Equipo: Intel Core i7-10700 (8 núcleos, 16 hilos), 32 GB, Windows 11. Un solo proceso y sin otras baterías en marcha.
Las cifras del prototipo son las del 26/12, en un equipo de 16 hilos. Repetido hoy en este, Python dio entre 457 y
1.047 ms.

La lectura del PNG va aparte y se midió en [otro registro](2026-12-26_lectura_png_tamano_real.md).

Las baterías se pasaron solo en ucrt64. En clang64 se midió el coste y se pasaron los tests de CTest.

## Decisión

**Métodos:** los elegidos el 26/12. Aquí no se vuelven a comparar. **Aceptación del C++:** sí, cumple todos los márgenes.

**Técnicas descartadas:** están, con su motivo y su prueba, en el [apartado 1 del registro del
26/12](2026-12-26_deteccion_satelite.md#1-decisión).

**`dpot::detection::findBlobs`, no usada.** Es la función de `dpot` que agrupa píxeles en manchas
(`libs/dpot/includes/detection/blobs.h`). No se puede usar tal cual sin cambiar el método:

- Admite un solo fondo y un solo umbral para toda la imagen. El prototipo los calcula por celdas, porque el fondo y el
  ruido cambian de una zona a otra.
- Une los píxeles por los lados (conectividad 4). El prototipo también los une por las esquinas (conectividad 8), así que
  saldrían otras manchas.
- No devuelve la caja, el pico ni la SNR de la mancha, y el detector los necesita.
- Su alargamiento no incluye el tamaño del píxel: una mancha de una sola fila sale redonda.

Como `dpot` no se modifica, las manchas se calculan en `libs/core/src/satellite/image_ops.cpp`.

## Limitaciones

**Del método, heredadas del prototipo:**

- **Punta saturada en la RASA.** Si la punta del haz satura, un objeto situado ahí no se ve, ni siquiera en la imagen en
  bruto (E8).
- **`mascara_haz` puede tomar cielo por haz cuando no hay láser** y borrar el objeto. Pasa en el fotograma 32 de
  STAR_DENEB `19_12` (E5). El paso a C++ no lo corrige.
- **Las maniobras no están probadas.** Ninguna serie sintética tiene una.
- **No se mide el acierto en fotos reales:** no hay posiciones verdaderas.

**De la integración:**

- **La máquina ignora el aviso de maniobra si no hay candidata.** En una maniobra, el detector de la RASA no da candidata
  y avisa con `global_change`. La máquina cuenta ese fotograma como un fallo más
  ([estados.md](../diseno/estados.md) §8, fila 3). La PR #97 propone que pase a `Unstable`; al entrar,
  hay que actualizar `test_manoeuvre` en `IT_PipelineSatellite`.
- **El centro de búsqueda de la RASA, (3060, 2110), es una estimación nuestra.** Falta que el ROA lo confirme
  ([pregunta 9](../preguntas.md)).
- **Ni la GUI ni la CLI cargan todavía el mapa de píxeles calientes.** La configuración lo admite (`hot_pixels`), pero por
  defecto va vacía. Las sintéticas no usan mapa.
- **Sin mapa, la RASA puede seguir un píxel caliente.** En la serie real ETALON2 del 28/10 (50 fotogramas) las 41
  candidatas caen en el píxel (3075, 2014), 31 de ellas en `Tracking`. Con el mapa
  (`prototipo_satelite/pruebas/calientes_rasa.json`) salen 46 candidatas junto al centro de búsqueda. La GUI y la CLI
  deben cargarlo antes de usar el detector.
- **Sin reescalado con binning.** Las distancias de la RASA están en píxeles del fotograma y no cambian con el binning ni
  con `reduction_k`. No tenemos series así.
- **El detector de haz no forma parte de este trabajo.** La máscara de haz de la RASA es un paso interno: no se publica.

## Cómo repetirlo

Con el entorno del ROA, desde la raíz del repositorio. `<build>` es la carpeta de compilación.

```
cmake -S . -B <build> -G Ninja -DCMAKE_BUILD_TYPE=Release -DDEGORAS_BUILD_BENCH=ON
cmake --build <build>
ctest --test-dir <build> -R Satellite --output-on-failure
```

Baterías y coste, con `prototypes/python/prototipo_satelite/pruebas/comparar_cpp.py` y el banco
`prototypes/bench/BM_DeteccionSatelite.cpp`:

```
python -X utf8 prototypes/python/prototipo_satelite/pruebas/comparar_cpp.py <salida> \
       --banco <build>/prototypes/bench/BM_DeteccionSatelite.exe --dll <carpetas con las DLL> \
       --gate-misses 5 10 --procesos 4
```

Escribe `<salida>/informe_<hash del ejecutable>.md`, de donde salen las cifras de este registro. Genera 819 series, las
borra según las procesa y, si se corta, continúa al relanzarlo. El coste se mide al final, sin nada más en marcha; para
medir solo el coste: `--pruebas COSTE`.
