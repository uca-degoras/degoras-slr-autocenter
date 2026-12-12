**Degoras Optical Tracking PoF**

# Diseño del Modo de Estrellas

UCA  
PINF  
Curso académico 2026/2027

**Issue:** 8 (#21 en github) , milestone: Fase 1-Contratos 
**Requisitos:** §4 (dpot) y §5 (modo estrellas, plate solving)
**Closes:** #21
**Refs:** #29, #30 (cálculo de Az/El con SuperNOVAS)

Diseñador:  
Guillermo León Alcántara Espinosa

## Introducción

### Propósito

Este documento simplifica la documentación de la librería
`DegorasOpticalTracking_PoF`, de manera que sea un documento corto de
diseño del modo estrellas sobre `dpot`, explicando qué se usa como tal,
cómo se elige la estrella principal y cómo se obtiene su posición
predicha en la imagen.

Además indicará qué se debe añadir o sustituir en el diseño original
para que el cálculo del Az/El aplique nutación, aberración y
refracción.

**Requisitos que cubre:** §4 (`dpot`) y §5 (modo estrellas, plate solving).

### Contexto previo

El Modo Estrellas es una de las tres partes que debe poder realizar el
proyecto *Degoras* (Detección de Estrellas), la cual tiene como
finalidad poder detectar y medir estrellas a partir de imágenes del
cielo tomadas con las cámaras RASA-8 y SFEL-RX600 del ROA. Con la
librería `dpot`, desarrollada por el equipo del ROA, actualmente
resuelve:

1. *Stacking*: Alineamiento de frames en una imagen apilada

2. Resolución de placa en 12-17 ms por imagen del RASA 8.

3. Identificación y medida de estrellas FK5.

4. La estrella única de la cámara del receptor de SFEL (centroide,
  diafragma de campo y mapa de exceso de verde)

5. Apuntado: Az/El aproximados de una estrella, el modelo de cada cámara
  (escala y giro calibrados) y el desvío estrella-eje en los ejes de la
  montura.

### Identificación del problema

Ahora el apuntado, como se había dicho, no aplica nutación, aberración y
refracción, y además usa estándares técnicos y resoluciones más antiguos
y menos precisos, como por ejemplo IAU 1982, por lo que se requiere un
nuevo diseño de este. Y la refracción necesitará usar la
presión/temperatura/humedad del día en el que se tomaron las imágenes o, en
caso de no poder obtenerlas, usar la atmósfera estándar a nivel del
mar.  
Como solución se ha planteado usar **SuperNOVAS C/C++**, una librería
astronómica de alta precisión para cálculos astronómicos rápidos, la
cual implementa las resoluciones IAU 2000 e IAU 2006 y soporta el
sistema de referencia J2000.

## Estructura de la librería `dpot`

### Descripción

La librería `dpot` es una librería estática y dos programas desarrollada
en C++, la cual está dividida en una estructura de capas:

| Capa | Qué tiene | Puede incluir |
| --- | --- | --- |
| common | Clase `Frame` y `FloatImage`, ángulos y `RaDec` (Ascensión Recta y Declinación), operaciones de estadística robusta, `parallelFor`, `UtcTime` y fechas julianas | --- |
| io | PNG (stb), `Canvas` para dibujar resultados, la hora de captura de cada imagen | common |
| catalog | FK5 (I/149A + I/175) con movimiento propio, nombres propios IAU | common |
| detection | Fondo por celdas, detector rápido de estrellas, binning, Bayer, manchas conectadas, diafragma, exceso de verde | common |
| wcs | La solución de placa (`Wcs`: TAN + CD + SIP), cielo ↔ píxel | common |
| measure | Medida de una estrella donde la solución la predice; la estrella única de SFEL | detection, common |
| solve | **La costura con faster-astap** (`solver.h`) | detection, wcs, common |
| pointing | Az/El (Horizonte), ángulo paraláctico, modelo de cámara, desvío estrella--eje, par TPOINT\* | common |
| apps | `dpot_identify`, `dpot_spot` | todas |

*Estructura por capas de la librería `dpot`.*

\* **Nota sobre pointing:** Se sustituirá el uso
de la función `pointing::toHorizon` por una implementación basada en
SuperNOVAS dentro del módulo `libs/astrometry`, manteniendo intacta la
librería original `dpot`.  

### Salida y Calibración de las Cámaras

**`dpot_identify` (RASA 8: ASI2600MM Pro)** →  Lleva el flujo
completo de la resolución astrométrica (plate solving) de la imagen del
cielo y el que mide y compara cada una de las estrellas del catálogo FK5
que hay en ella. Permite dos métodos de resolución:

- Blind (por defecto): Busca la región del cielo sin conocer previamente
  el apuntado.

- Hinted (`--hint`): Utiliza la posición conocida de la estrella objetivo
  y realiza una búsqueda en espiral alrededor de ellas.

**`dpot_spot` (receptor SFEL: ASI585MC Pro)** →  Localiza una
estrella brillante, mide su posición con precisión subpíxel, analiza su
estabilidad y calcula su desviación respecto al centro de la cámara de un
telescopio. También permite analizar posibles señales asociadas a un
láser verde de 532 nm.

En resumen, `dpot_identify` utiliza las estrellas del cielo como
referencia para determinar el apuntado real del telescopio y medir su
error mientras que `dpot_spot` mide dónde llega la luz de una estrella al
sensor del receptor, su estabilidad y su desplazamiento, sin necesidad
de identificarla astronómicamente. Las dos son herramientas
complementarias para la calibración de las cámaras CMOS.

### Flujo de `dpot_identify` (Modo Estrellas)

En la siguiente tabla se presentan las etapas del procesamiento, las
funciones responsables, sus tipos de entrada y salida, y los módulos a
los que pertenecen.

| Etapa | Funciones | Módulo | Decisión de diseño |
| --- | --- | --- | --- |
| **1. Carga de catálogos** | `readFk5(catalogs, fk5, &error)` | `catalog` / `fk5.h` | Reutilizar |
|  | `findFk5(fk5, number)` | `catalog` / `fk5.h` | Reutilizar |
|  | `readIauNames(path)` | `catalog` / `star_names.h` | Reutilizar |
| **2. Lectura de imagen y fecha** | `loadFrame(path, frame, &error)` | `io` / `png_io.h` | Reutilizar |
|  | `captureTime(path, utc)` | `io` / `capture_time.h` | Reutilizar |
|  | `julianYearsSinceJ2000(utc)` | `common` | Reutilizar |
| **3. Detección y resolución astrométrica** | Detector de estrellas | `detection` | Reutilizar |
|  | `Solver::open(config, solver, &error)` | `solve` / `solver.h` | Reutilizar |
|  | `Solver::solve(frame, request)` | `solve` / `solver.h` | Reutilizar |
| **4. Proyección del catálogo FK5** | `positionAt(star, years)` | `catalog` | Reutilizar |
|  | `skyToFrame(wcs, position, x, y)` | `wcs` | Reutilizar |
| **5. Medición de estrellas** | `measureStar(frame, x, y, measurement)` | `measure` / `star_measure.h` | Reutilizar |
| **6. Error astrométrico** | `arcsecPerPixel(wcs)` | `wcs` | Reutilizar |
|  | `std::hypot(dx, dy)` | `cmath` | Reutilizar |
| **7. Desviación de apuntado** | `rasaCamera()` | `pointing` / `camera_model.h` | Reutilizar |
|  | `sfelSite()` | `pointing` | Reutilizar |
|  | `toHorizon(position, utc, site)` | `pointing` / `horizon.h` | **Sustituir por SuperNOVAS** |
|  | `starOffset(camera, x, y)` | `pointing` / `camera_model.h` | Reutilizar |
|  | `StarOffset` | `pointing` | **La añadimos nosotros**|
| **8. Estadísticas** | `mean(values)` | `common` / `stats.h` | Reutilizar |
|  | `stdev(values)` | `common` / `stats.h` | Reutilizar |
| **9. Generación de imágenes** | `writeAnnotated(...)` | `main.cpp` | Reutilizar |
|  | `Canvas::saveJpg(path)` | `io` / `canvas.h` | Reutilizar |
|  | `Canvas::savePng(path)` | `io` / `canvas.h` | Reutilizar |

*Etapas de procesamiento, funciones, módulos y decisiones de diseño del programa `dpot_identify`.*

## Cambios del Diseño original

La librería `dpot` debe dejarse tal cual dentro del repositorio, de manera
que el ROA pueda mandar versiones nuevas, por lo que usaremos
`libs/astrometry` como un módulo nuestro que usa `dpot` y SuperNOVAS.

De las funciones indicadas en la tabla anterior, se sustituirá el uso de
`pointing::toHorizon` por una implementación basada en SuperNOVAS. Las
demás funciones, incluida `StarOffset`, se reutilizarán sin modificar la
librería original. 

A continuación, se presenta una propuesta de los nuevos módulos y de
cómo se integrarán en `astrometry`:

### Apuntado: Az/El **[Propuesta]**

#### Nueva cabecera: `astrometry/include/astrometry/horizon.h`

- **Qué se puede aprovechar del `horizon.h` de `dpot`:**

  `pointing::sfelSite()`  →  Usa la posición de la estación.  
  `pointing::parallacticAngle`  →  No aplica al diseño (Dejar
  por si acaso).

- **Qué necesita `astrometry/include/astrometry/horizon.h`:**

  Funciones que apliquen estándares anteriores al IAU 2000 y cambiarla
  por funciones de la librería de SuperNOVAS (Mirar unidades). Deberá
  quedar una función `astrometry::toHorizon` a SuperNOVAS que pueda
  llamarse en el flujo principal.

  (`toHorizon` es un nombre de referencia como una función que calcula el
  Az/El, no tiene por qué llamarse así)

#### Parámetros de `astrometry::toHorizon`

`astrometry::toHorizon` deberá reimplementar `pointing::toHorizon` usando
los modelos de precesión y nutación modernos de la librería de
SuperNOVAS además de aplicar aberración y refracción usando
presión/temperatura/humedad del 28/10/2026 (día que se tomaron las
imágenes) o atmósfera estándar a nivel del mar.

Parámetro de orientación de la Tierra para la noche de las imágenes:

| Fecha (0h UTC) | xₚ (″) | yₚ (″) | UT1 − UTC (s) |
| --- | ---: | ---: | ---: |
| 2026-10-28 | 0,144251 | 0,318440 | -0,0517904 |
| 2026-10-29 | 0,142830 | 0,318192 | -0,0526037 |

**TAI − UTC = 37 s**

#### Test de pruebas en `astrometry::UT_Pointing.cpp`

Reimplementar la anterior aproximación implica generar nuevos test de
pruebas y quitar las de la anterior implementación. Verificar que pasa
el nuevo test.

### Referencia SuperNOVAS

Documentación de SuperNOVAS (C/C++):
[https://sigmyne.github.io/SuperNOVAS/](https://sigmyne.github.io/SuperNOVAS/doc/html/cpp/topics.html)

### Diseño de verificación de los test de integración

#### ¿Cómo elige `dpot_identify` la estrella?

La estrella se elige indicando su número FK5 como tercer argumento
posicional, con la siguiente instrucción:

```text
dpot_identify [opciones] <dir d80> <dir catálogos> <número FK5 objetivo> <png>

  --hint                 resolución guiada: búsqueda en espiral desde el objetivo(método faster-astap); por defecto a ciegas, por índice
  --radius <grados>      radio de búsqueda para --hint (por defecto 10)
  --fov <grados>         altura del encuadre (por defecto 2.25: RASA 8 + ASI2600MM Pro)
  --bin <n>              binning por software antes de la detección (por defecto 3)
  --stars <n>            número de estrellas que se pasan al solucionador (por defecto 200)
  --crop <f>             resolver usando la fracción central f de cada lado (por defecto 1)
  --sip 0|1              ajustar distorsión SIP (por defecto 1)
  --index <archivo>      caché del índice de quads (por defecto <dir d80>/../../index/d80.idx; se construye la primera vez, ~4 s, 0.9 GB)
  --out <dir>            por imagen: <nombre>.jpg con las estrellas del solucionador y las FK5 marcadas, y <nombre>_target.png
```

La estrella objetivo se selecciona mediante el argumento `<número FK5 objetivo>`.

#### ¿Cómo se obtiene la posición predicha de la estrella principal?

Una vez seleccionada la estrella principal mediante su número FK5, es
necesario obtener su posición predicha en la imagen para poder utilizar
`measureStar`.

Para ello:

1. Mediante `findFk5(fk5, number)` se obtiene la estrella principal del
  catálogo FK5.

2. Mediante `captureTime(path, utc)` y `julianYearsSinceJ2000(utc)` se
  obtiene la época de observación.

3. Mediante `positionAt(star, years)` se calculan las coordenadas
  ecuatoriales de la estrella teniendo en cuenta su movimiento propio.

4. Mediante `Solver::solve(frame, request)` se realiza la resolución
  astrométrica (plate solving) de la imagen y se obtiene la solución
  WCS.

5. Mediante `skyToFrame(wcs, position, x, y)` se proyectan las
  coordenadas ecuatoriales de la estrella sobre la imagen, obteniendo su
  posición predicha en píxeles (x, y).

6. Mediante `measureStar(frame, x, y, measurement)` se utiliza la
  posición predicha para localizar y medir la posición real de la
  estrella con precisión subpíxel.

Por último, se utilizarán las funciones del modelo de cámara de `dpot`,
incluida `StarOffset`, para expresar la desviación en los ejes de la
montura.

En caso de que no se obtenga una solución astrométrica válida o no se
pueda medir la estrella principal, se considerará que el procesamiento
de esa imagen no ha sido satisfactorio.

Este último tratamiento de errores es una propuesta de diseño adicional,
no un comportamiento de `dpot` que haya verificado.

El flujo quedaría así:

```text
Número FK5
    ↓
findFk5 → positionAt
    ↓
Solver::solve → WCS
    ↓
skyToFrame → (x, y)
    ↓
measureStar
    ↓
StarOffset → MountOffset
```

#### ¿Qué se necesita para verificar los test de integración? **[Supuesto]**

Importar los directorios `databases` e `images` desde el comprimido del
equipo del ROA (`DegorasOpticalTracking_Alumnos_2026-11-16.zip`) y cargar
la base de datos D80 dentro de `d80` (Se descarga en `LEEME.txt`).

Se crea un nuevo directorio llamado `DPOT_DATA_DIR` en la raíz del
repositorio y se importan los dos:

```text
DPOT_DATA_DIR
        |-- databases
            |-- d80
            `-- g05
        |-- images
            |-- RASA-8-ASI2600MMPRO
            `-- SFEL-RX600_ASI585MCPRO
```

**`DPOT_DATA_DIR/images` no se debe añadir a ninguna rama.**

Como tal esta pequeña sección queda fuera del diseño de este documento,
pero útil para probar los test de `dpot_identify`.

### Detalles del Diseño

En el repositorio nuestro módulo se llamará `astrometry` en
`libs/astrometry`.

La nueva estructura deberá quedar de la siguiente manera:

```text
astrometry
        |-- include
            |-- astrometry
                (Cabeceras de Az/El con SuperNOVAS)
        `-- src
            (Implementación del cálculo del Az/El con SuperNOVAS)
```

Los tests irán en `tests/astrometry` en la raíz del repositorio.
