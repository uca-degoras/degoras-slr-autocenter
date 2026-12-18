cmake_minimum_required(VERSION 3.31)

project(degoras_slr_autocenter LANGUAGES CXX)

# Raíz de las carpetas databases/, images/ e index/ que leen los tests IT_* de dpot (están en .gitignore).
# Si faltan, esos tests salen como Skipped. Se fija antes de add_subdirectory para que dpot no use su valor por defecto.
set(DPOT_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}" CACHE PATH "Carpeta con databases/, images/ e index/")

# Necesario en la raíz: sin él, ctest ejecutado desde el árbol de compilación raíz no ve los tests de dpot.
include(CTest) # Llama a enable_testing() y define BUILD_TESTING, que usan las librerías para crear sus tests

# Librería del ROA, sin modificar. Define sus tests (UT_*, IT_*, FA_*) con add_test.
add_subdirectory(libs/dpot)

# Librería de fuente de fotogramas (Issue #24 / Plan 11)
add_subdirectory(libs/frame_source)

# Interfaz gráfica Qt Widgets (Qt aislado exclusivamente en apps/gui).
option(BUILD_GUI "Compilar la interfaz gráfica Qt 6 (apps/gui)" OFF)

if(BUILD_GUI)
    find_package(Qt6 QUIET COMPONENTS Widgets)
    if(Qt6_FOUND)
        add_subdirectory(apps/gui)
    else()
        message(STATUS "Qt6 Widgets no encontrado: se omite apps/gui (BUILD_GUI=ON)")
    endif()
endif()