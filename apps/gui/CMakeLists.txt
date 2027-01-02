find_package(Qt6 QUIET COMPONENTS Widgets)
if(NOT Qt6_FOUND)
    message(WARNING "Qt6 Widgets no encontrado: se omite apps/gui (usa -DDEGORAS_BUILD_GUI=OFF para silenciar este aviso)")
    return()
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

# Parte A (issue 22): puente entre libs/core y Qt (hilos, LatestSink, conversión a QImage y
# geometría estática de calibración para el overlay). Qt queda estrictamente aislado en apps/gui.
add_library(degoras_gui_core STATIC
    src/FrameImageConverter.h
    src/FrameImageConverter.cpp
    src/SessionOverlayGeometry.h
    src/SessionOverlayGeometry.cpp
    src/GuiSessionController.h
    src/GuiSessionController.cpp
)

target_include_directories(degoras_gui_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_features(degoras_gui_core PUBLIC cxx_std_20)
set_target_properties(degoras_gui_core PROPERTIES CXX_EXTENSIONS OFF)
target_compile_options(degoras_gui_core PRIVATE -Wall -Wextra -Wpedantic)

target_link_libraries(degoras_gui_core
    PUBLIC
        Qt6::Widgets
        degoras::core
)

# Parte B (issue 22): presentación visual Qt Widgets (ventana principal, controles y overlay ROA).
add_executable(degoras_gui
    src/main.cpp
    src/MainWindow.h
    src/MainWindow.cpp
    src/OverlayCanvasWidget.h
    src/OverlayCanvasWidget.cpp
)

target_compile_features(degoras_gui PRIVATE cxx_std_20)
set_target_properties(degoras_gui PROPERTIES CXX_EXTENSIONS OFF)
target_compile_options(degoras_gui PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(degoras_gui PRIVATE degoras_gui_core)

if(BUILD_TESTING)
    add_executable(IT_GuiSessionController
        tests/IT_GuiSessionController.cpp
    )
    target_compile_features(IT_GuiSessionController PRIVATE cxx_std_20)
    set_target_properties(IT_GuiSessionController PROPERTIES CXX_EXTENSIONS OFF)
    target_compile_options(IT_GuiSessionController PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(IT_GuiSessionController PRIVATE degoras_gui_core)
    target_include_directories(IT_GuiSessionController PRIVATE
        "${CMAKE_SOURCE_DIR}/libs/dpot/testing/support"
    )
    target_compile_definitions(IT_GuiSessionController PRIVATE
        CALIBRATION_JSON_PATH="config/calibration.json"
    )
    add_test(NAME IT_GuiSessionController
             COMMAND IT_GuiSessionController
             WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(IT_GuiSessionController PROPERTIES LABELS "unit")
endif()
