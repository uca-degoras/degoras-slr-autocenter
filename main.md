::: titlepage
**Degoras Optical Tracking PoF**

**Diseño del Modo de Estrellas**

UCA\
PINF\
Curso académico 2026/2027

Diseñador:\
Guillermo León Alcántara Espinosa\
:::

# Introducción

## Propósito

Este documento simplifica la documentación de la librería
*DegorasOpticalTracking_Po*F, de manera que sea un documento corto de
diseño del modo estellas sobre *dpot*, explicando qué se usa como tal y
cómo se elige la estrella principal. Además indicará qué se debe añadir
o sustituir en el diseño de *dpot* para que el cálculo del Az/El aplique
nutación, aberración y refracción, el cual no aplica en el diseño
original.

## Contexto previo

El Modo Estrellas es una de las tres partes que debe poder realizar el
proyecto *Degoras* (Detección de Estrellas), la cual tiene como
finalidad poder detectar y medir estrellas a partir de imagenes del
cielo tomadas con las cámaras RASA-8 y SFEL-RX600 del ROA. Con la
librería *dpot*, desarrollada por el equipo del ROA, actualmente
resuelve:

- 1\. *Stacking*: Alineo de frames en una imagen apilada

- 1\. Resolución de placa en 12-17 ms por imagen del RASA 8.

- 2\. Identificación y medida de estrellas FK5.

- 3\. La estrella única de la cámara del receptor de SFEL (centroide,
  diafragma de campo y mapa de exceso de verde)

- 4\. Apuntado: Az/El aproximados de una extella, el modelo cada cámara
  (escala y giro calibrados) y el desvío estrella-eje en los ejes de la
  montura.

## Identificación del problema

Ahora el apuntado, como se había dicho, no aplica nutación, aberración y
refracción, y además usa estándares técnicos y resoluciones más antiguos
y menos precisos, como por ejemplo IAU 1982, por lo que se requiere un
nuevo diseño de este. Y la refracción necesitará usar la
presión/temperatura/humedad del día en el que se tomó las imagénes o, en
caso de no poder obtenerlas, usar la atmósfera estandard a nivel del
mar.\
Como solución se ha planteado usar **SuperNOVAS C/C++**, una librería
astronómica de alta precisión para cálculos astronómicos rápidos, la
cual implementa las resoluciones IAU 2000 e IAU 2006 y soporta el
sistema de referencia J2000.

# Estructura de la librería *dpot*

## Descripción

La librería *dpot* es una librería estática y dos programas desarrollada
en C++, la cual esta dividida en una estructura de capas:

::: {#tab:dpot-capas}
  [Capa]{.nodecor}   Qué tiene                                                                                                                                                     Puede incluir
  ------------------ ------------------------------------------------------------------------------------------------------------------------------------------------------------- ------------------------
  common             Clase `Frame` y `FloatImage`, ángulos y RaDec(Ascensión Recta y Declinación),Operaciones de estadística robusta, `parallelFor`, `UtcTime` y fechas julianas   ---
  io                 PNG (stb), `Canvas` para dibujar resultados, la hora de captura de cada imagen                                                                                common
  catalog            FK5 (I/149A + I/175) con movimiento propio, nombres propios IAU                                                                                               common
  detection          Fondo por celdas, detector rápido de estrellas, binning, Bayer, manchas conectadas, diafragma, exceso de verde                                                common
  wcs                La solución de placa (`Wcs`: TAN + CD + SIP), cielo $\leftrightarrow$ píxel                                                                                   common
  measure            Medida de una estrella donde la solución la predice; la estrella única de SFEL                                                                                detection, common
  solve              **La costura con faster-astap** (`solver.h`)                                                                                                                  detection, wcs, common
  pointing           Az/El (Horizonte), ángulo paraláctico, modelo de cámara, desvío estrella--eje, par TPOINT[\*]{style="color: blue"}                                            common
  apps               `dpot_identify`, `dpot_spot`                                                                                                                                  todas

  : Estructura por capas de la librería *dpot*.
:::

[\*]{style="color: blue"}pointing: Sustituir diseño original *horizon.h*
a *horizon_Novas.h*.\

## Salida y Calibración de las Cámaras

**dpot_identify (RASA 8: ASI2600MM Pro)**$\rightarrow$ Lleva el fujo
completo de la resolución astrométrica (plate solving) de la imagen del
cielo y el que mide y compara cada una de las estrellas del catálogo FK5
que hay en ella. Permite dos métodos de resolución:

- Blind (por defecto): Busca la región del cielo sin conocer previamente
  el apuntado.

- Hinted (--hint): Utiliza la posición conocida de la estrella objetivo
  y realiza una busqueda en espiral alrededor de ellas.

**dpot_spot (receptor SFEL: ASI585MC Pro)**$\rightarrow$ Localiza una
estrella brillante, mide su posición con presición subpixel, analiza su
estabilidad y cacula su desviación respecto al centro de la cámara de un
telescopio. Tambien permite analizar posibles señales asociadas a un
láser ver de 532 nm.\
\
En resumen, dpot_identify utiliza las estrellas del cielo como
referencia para determinar el apuntado real del telescopio y medir su
error mientras que dpor_spot mide dónde llega la luz de una estrella al
sensor del receptor, su estabilidad y su desplazamiento, sin necesidad
de identificarla astronómicamente. Las dos son herramientas
complementarias para la calibración de las cámaras CMOS.

## Flujo de dpot_identify (Modo Estrellas)

En la siguiente tabla se presentan las etapas del procesamiento, las
funciones responsables, sus tipos de entrada y salida, y los módulos a
los que pertenecen.

::: {#tab:dpot_identify_workflow}
+-------------------------+-----------------------------------------+------------------+
| **Etapa**               | **Funciones**                           | **Módulo**       |
+:========================+:========================================+:=================+
| **Etapa**               | **Funciones**                           | **Módulo**       |
+-------------------------+-----------------------------------------+------------------+
| 1\. Carga de catálogos  | `readFk5(catalogs, fk5, &error)`        | `catalog`        |
|                         |                                         |                  |
|                         | `findFk5(fk5, number)`                  | `fk5.h`          |
|                         |                                         |                  |
|                         | `readIauNames(path)`                    | `star_names.h`   |
+-------------------------+-----------------------------------------+------------------+
| 2\. Lectura de imagen y | `loadFrame(path, frame, &error)`        | `io`             |
| fecha                   |                                         |                  |
|                         | `captureTime(path, utc)`                | `common`         |
|                         |                                         |                  |
|                         | `julianYearsSinceJ2000(utc)`            | `png_io.h`       |
|                         |                                         |                  |
|                         |                                         | `capture_time.h` |
+-------------------------+-----------------------------------------+------------------+
| 3\. Detección y         | `Solver::open(config, solver, &error)`  | `solve`          |
| resolución astrométrica |                                         |                  |
|                         | `Solver::solve(frame, request)`         | `solver.h`       |
+-------------------------+-----------------------------------------+------------------+
| 4\. Proyección del      | `positionAt(star, years)`               | `catalog`        |
| catálogo FK5            |                                         |                  |
|                         | `skyToFrame(wcs, position, x, y)`       | `wcs`            |
+-------------------------+-----------------------------------------+------------------+
| 5\. Medición de         | `measureStar(frame, x, y, measurement)` | `measure`        |
| estrellas               |                                         |                  |
|                         |                                         | `star_measure.h` |
+-------------------------+-----------------------------------------+------------------+
| 6\. Error astrométrico  | `arcsecPerPixel(wcs)`                   | `wcs`            |
|                         |                                         |                  |
|                         | `std::hypot(dx, dy)`                    | `cmath`          |
+-------------------------+-----------------------------------------+------------------+
| 7\. Desviación de       | `rasaCamera()`                          | `pointing`       |
| apuntado                |                                         |                  |
|                         | `sfelSite()`                            | `camera_model.h` |
|                         |                                         |                  |
|                         | `toHorizon(position, utc, site)`        |                  |
|                         |                                         |                  |
|                         | `starOffset(camera, x, y)`              |                  |
+-------------------------+-----------------------------------------+------------------+
| 8\. Estadísticas        | `mean(values)`                          | `common`         |
|                         |                                         |                  |
|                         | `stdev(values)`                         | `stats.h`        |
+-------------------------+-----------------------------------------+------------------+
| 9\. Generación de       | `writeAnnotated(...)`                   | `main.cpp`       |
| imágenes                |                                         |                  |
|                         | `Canvas::saveJpg(path)`                 | `io`             |
|                         |                                         |                  |
|                         | `Canvas::savePng(path)`                 | `canvas.h`       |
+-------------------------+-----------------------------------------+------------------+
|                         |                                         |                  |
+-------------------------+-----------------------------------------+------------------+

: Etapas de procesamiento, funciones y módulos del programa
dpot_identify.
:::

# Cambios del Diseño original

## Apuntado: Az/El

### Nuevo módulo: horizon.h $\leftrightarrow$ horizon_Novas.h

- **Qué dejar:**

  *pointing::sfelSite()* $\rightarrow$ Usa la posición de la estación.\
  *pointing::parallacticAngle* $\rightarrow$ No aplica al diseño (Dejar
  por si acaso).

- **Qué sustituir:**

  Funciones que apliquen estandares anteriores al IAU 2000 y cambiarla
  por funciones de la libreria de SuperNOVAS (Mirar unidades). Deberá
  quedar una funcion *pointing::toHorizon* que pueda llamarse en el
  flujo principal.

### pointing::*toHorizon* $\rightarrow$ pointing::*toHorizon_Novas*.

*toHorizon_Novas* deberá reimplementar toHorizon usando los modelos de
precesión y nutación modernos de la librería de SuperNOVAS ademas de
aplicar aberración y refracción usando presión/temperatura/humedad del
28/10/2026 (día que se tomaron las imágenes) o atmósfera estandard a
nivel del mar.\
\
Parámetro de orientación de la Tierra para la noche de las imágenes:

::: center
  **Fecha (0h UTC)**     **$x_p$ ($^{\prime\prime}$)**   **$y_p$ ($^{\prime\prime}$)**   **$\mathrm{UT1}-\mathrm{UTC}$ (s)**
  -------------------- ------------------------------- ------------------------------- -------------------------------------
  2026-10-28                                  0,144251                        0,318440                            -0,0517904
  2026-10-29                                  0,142830                        0,318192                            -0,0526037

**$\mathrm{TAI}-\mathrm{UTC} = 37\,\mathrm{s}$**
:::

### Nuevo test de pruebas en *UT_Pointing.cpp*

Reimplementar la anterior aproximación implica generar nuevos test de
pruebas y quitar las de la anterior implementación. Verificar que pasa
el nuevo test.

## Referencia SuperNOVAS

Documentación de SuperNOVAS (C++):
[https://sigmyne.github.io/SuperNOVAS](https://sigmyne.github.io/SuperNOVAS/doc/html/cpp/topics.html)

## Diseño y verificación de los test de integración con la base D80

Importar los directorios *databases* e *images* desde el comprimido del
equipo del ROA (DegorasOpticalTracking_Alumnos_2026-11-16.zip) y cargar
la base de datos D80 dentro de d80 (Se descarga en LEEME.txt).

Se crea un nuevo directorio llamado DPOT_DATA_DIR en la raiz del
repositorio y se importan los dos:

> DPOT_DATA_DIR
>         |-- databases
>             |-- d80
>             `-- g05
>         |-- images
>             |-- RASA-8-ASI2600MMPRO
>             `-- SFEL-RX600_ASI585MCPRO 

El directorio de imagenes es solo para la rama del programador, no se
lleva al main.

Tras cargar, verificar que los test IT_SolveRASA y IT_SpotSfel pasan
cargando los nuevos directorios.

## Detalles del Diseño

En el repositorio la nueva version de dpot se llamará astrometry como
libs/astrometry.\
\
La nueva estructurá deberá quedar de la siguiente manera (Se marca lo
que cambia de dpot):

> astronometry  
>         |-- cmake (Modificar en Arquitectura) 
>         |-- data (=)
>         |-- docs (Modificar y cambiar por los nuevos modulos)
>         |-- includes 
>             (-, cambia pointing::horizon.h <-> pointing::horizon_Novas.h)
>         |-- sources 
>             (-, cambia pointing::horizon.cpp <-> pointing::horion_Novas.cpp)
>             (sustituir las llamadas toHorizon por la nuevas en 
>             dpot_identify/main.cpp)
>         |-- testing (Modificar UT_Pointing.cpp)
>         `-- thirparty (=)
>         
