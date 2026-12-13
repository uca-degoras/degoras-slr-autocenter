# degoras-slr-autocenter

Prueba de concepto de centrado automático por imagen CMOS para la Estación SLR del
Real Instituto y Observatorio de la Armada (ROA), San Fernando – Proyecto Degoras.
Grupo de estudiantes de la Universidad de Cádiz.

A partir de imágenes PNG y vídeos AVI de ASICap (no hay FITS), mide en cada fotograma el desvío
del objeto, y del haz láser si se ve, respecto a un punto de referencia configurable (centro del
sensor, diafragma de campo o eje del receptor). El desvío se da en píxeles y en arcsec Az/El, con el
acimut en las dos formas (cielo y encoder). Una sola aplicación con tres modos sobre el mismo núcleo:
**estrellas**, **satélite** y **haz láser**. El ROA integra la salida en su bucle de control; nosotros
no movemos la montura. Requisitos y datos confirmados: `docs/contexto_proyecto.md`.

## Estructura
| Carpeta | Contenido |
|---|---|
| `docs/` | Requisitos, diseño, registro de experimentos y actas |
| `libs/dpot` | Librería del ROA (DegorasOpticalTracking, GPL-3.0-or-later), copiada **sin modificar**; ver `libs/dpot/docs/` |
| `libs/frame_source` | Fuente de fotogramas: secuencia PNG (sobre `dpot`), fuente en memoria y ritmo Fast/Realtime; vídeo cuando haya FFmpeg (hasta entonces, los AVI se convertirán a PNG con un script de `prototypes/python/`, pendiente; ver contexto §3); DegorasASI más adelante (sin Qt) |
| `libs/calibration` | Calibración por cámara desde un JSON, sobre `pointing::CameraModel`: puntos de referencia y conversión px → arcsec (sin Qt) |
| `libs/core` | Estabilidad, preprocesado, detección, centroide, haz, conversión y máquina de estados (sin Qt) |
| `libs/astrometry` | Plate solving (faster-astap vía `dpot`) y Az/El observados con SuperNOVAS (sin Qt) |
| `libs/mount_signal` | Entrada de la señal «montura aplicando offsets / en tránsito» (sin Qt) |
| `libs/result` | Estructura de salida y serialización a JSON (sin Qt) |
| `apps/gui` | Interfaz Qt Widgets |
| `apps/cli` | Procesado de series sin GUI, con volcado a CSV y JSON |
| `prototypes/python` | Pruebas rápidas de filtros y algoritmos |
| `tests` | Pruebas y recortes pequeños de datos |

Instrucciones de compilación: pendientes (issue 16).

## Entorno
Se compila dentro del Dev Drive del ROA (MSYS2 + vcpkg, kits clang64 y ucrt64 de Qt Creator).
Clonar el repo en `<unidad>:\workspace`. Solo CMake.

## Requisitos
**SuperNOVAS 1.8.0** (Az/El observados de estrellas; ver §7 y §9 de `docs/contexto_proyecto.md`). El port de la baseline
(1.7.2) no compila con MinGW, porque MSYS2 no trae `<threads.h>`. Ángel (ROA) facilitó un overlay port con el
parche `mingw-srwlock.patch`, que está en `vcpkg-overlays/supernovas/`. No toca `<unidad>:\overlays`.

Instalación, una vez por toolchain, desde la shell de **cada** lanzador (el vcpkg y el triplet son los del entorno),
en la raíz del repo:

| Lanzador | Triplet |
|---|---|
| `<unidad>:\env\launcher\degoraspocprocvideo_ucrt64_env_launcher.bat` | `x64-mingw-ucrt-dynamic-release` |
| `<unidad>:\env\launcher\degoraspocprocvideo_clang64_env_launcher.bat` | `x64-mingw-clang-dynamic-release` |

    vcpkg install "supernovas[cpp]" --overlay-ports=vcpkg-overlays

`--overlay-ports` se suma a `VCPKG_OVERLAY_PORTS` del lanzador, así que los overlays del ROA siguen activos.
Comprobación: `vcpkg list supernovas` debe mostrar `1.8.0#1` en el triplet. Uso en CMake:
`find_package(supernovas CONFIG REQUIRED)` y `supernovas::core` (C) y `supernovas::cpp` (C++).

## Datos
Imágenes y bases de estrellas no se suben al repositorio: ver la última sección («Librería dpot, licencia y bases de estrellas»).

## Flujo de trabajo
Nada se sube directamente a `main`: rama propia → pull request → una aprobación → squash merge.

## Librería dpot, licencia y bases de estrellas
- `libs/dpot/` es la librería `dpot` de Ángel (ROA), copiada tal cual. Incluye faster-astap
  (MPL-2.0, con su `LICENSE` en `libs/dpot/thirdparty/faster-astap/`) y stb (MIT o dominio público).
  El catálogo de nombres de estrellas IAU-CSN incluido en `dpot` es Creative Commons **con atribución**:
  hay que citar al WG Star Names de la IAU.
- Como incorporamos código GPL-3.0-or-later, el repo lleva el texto de la GPL-3.0 en `LICENSE`.
- Las bases de estrellas de ASTAP (D80, 1,3 GB; G05 opcional), las imágenes de prueba y el índice
  de plate solving **no se suben**. Se descargan a la raíz del repo, en `databases/d80/` y
  `databases/g05/` (instrucciones en `docs/dpot_databases_LEEME.txt`). `databases/`, `images/` e `index/`
  están en `.gitignore`. Sin ellas los tests `IT_*` salen como Skipped.


## Compilación

### Presets disponibles
| Preset | Toolchain | Configuración | Triplet de vcpkg |
|---|---|---|---|
| `ucrt64-deb` | ucrt64 (`gcc`/`g++`) | Debug | `x64-mingw-ucrt-dynamic-release` |
| `ucrt64-rel` | ucrt64 (`gcc`/`g++`) | Release | `x64-mingw-ucrt-dynamic-release` |
| `clang64-deb` | clang64 (`clang`/`clang++`) | Debug | `x64-mingw-clang-dynamic-release` |
| `clang64-rel` | clang64 (`clang`/`clang++`) | Release | `x64-mingw-clang-dynamic-release` |

### Comandos
Deben lanzarse desde la raíz del repositorio.
Vease `<preset>` como uno de los cuatro mostrados en la anterior tabla.


Muestra la lista de presets disponibles:

    S:\msys64\ucrt64\bin\cmake.exe --list-presets

Configura cmake, leyendo las opciones del preset y preparando la carpeta de compilación. (Paso previo a la compilación obligatorio):

    S:\msys64\ucrt64\bin\cmake.exe --preset <preset>

Compila:

    S:\msys64\ucrt64\bin\cmake.exe --build --preset <preset>

Ejecuta las pruebas:

    S:\msys64\ucrt64\bin\ctest.exe --preset <preset>

Atajo para configurar, compilar y probar a la vez:
 
    S:\msys64\ucrt64\bin\cmake.exe --workflow --preset <preset>

Los presets de pruebas terminan con error si el proyecto no registra ningún test (`noTestsAction: error`). Los tests
`IT_*` salen como Skipped si faltan las bases de estrellas.

Para simplificar la escritura de los comandos, podemos definir funciones para cmake y ctest:

    function cmake { & "S:\msys64\ucrt64\bin\cmake.exe" @args }
    function ctest { & "S:\msys64\ucrt64\bin\ctest.exe" @args }

Estas funciones se puede crear usando el cmake/ctest alojados en la carpeta de ucrt64 o clang64 independientemente. Por la construcción del proyecto, tenemos dos copias identicas de cmake en dos carpetas distintas. Funcionará para los dos toolchains sin importar que PATH escribas al llamar el ejecutable o creando la función.