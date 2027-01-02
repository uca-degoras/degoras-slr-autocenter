cmake_minimum_required(VERSION 3.31)

project(degoras_slr_autocenter LANGUAGES CXX)

# Raíz de las carpetas databases/, images/ e index/ que leen los tests IT_* de dpot (están en .gitignore).
# Si faltan, esos tests salen como Skipped. Se fija antes de add_subdirectory para que dpot no use su valor por defecto.
set(DPOT_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}" CACHE PATH "Carpeta con databases/, images/ e index/")

# Necesario en la raíz: sin él, ctest ejecutado desde el árbol de compilación raíz no ve los tests de dpot.
include(CTest) # Llama a enable_testing() y define BUILD_TESTING, que usan las librerías para crear sus tests

# Librería del ROA, sin modificar. Define sus tests (UT_*, IT_*, FA_*) con add_test.
add_subdirectory(libs/dpot)

# Prototypes de tests
option(DEGORAS_BUILD_BENCH "Compilar los benchmarks de prototypes/bench" OFF)
if(DEGORAS_BUILD_BENCH)
    add_subdirectory(prototypes/bench)
endif()

# Módulos del proyecto.
add_subdirectory(libs/frame_source)

# Calibración por cámara: tipos y carga del JSON de calibraciones
add_subdirectory(libs/calibration)
add_subdirectory(libs/astrometry)

# Salida del seguimiento: tipos y serialización JSON
add_subdirectory(libs/result)

# Señales externas: señal de montura y laser_firing
add_subdirectory(libs/mount_signal)

# Núcleo: máquina de estados, pipeline por fotograma y sesión
add_subdirectory(libs/core)

# Simulador «en vivo»: lectura anticipada, incidencias y escenario sobre frame_source y mount_signal
add_subdirectory(libs/simulator)

# CLI: volcado de resultados sin GUI
add_subdirectory(apps/cli)

# Interfaz gráfica Qt Widgets (Qt aislado en apps/gui).
option(DEGORAS_BUILD_GUI "Compilar la interfaz gráfica Qt 6 (apps/gui)" ON)
if(DEGORAS_BUILD_GUI)
    add_subdirectory(apps/gui)
endif()