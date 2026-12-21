find_package(Qt6 QUIET COMPONENTS Widgets)
if(NOT Qt6_FOUND)
    message(WARNING "Qt6 Widgets no encontrado: se omite apps/gui (usa -DDEGORAS_BUILD_GUI=OFF para silenciar este aviso)")
    return()
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

add_executable(degoras_gui
    src/main.cpp
    src/MainWindow.h
    src/MainWindow.cpp
    src/OverlayCanvasWidget.h
    src/OverlayCanvasWidget.cpp
)

target_compile_features(degoras_gui PRIVATE cxx_std_20)
target_link_libraries(degoras_gui PRIVATE Qt6::Widgets)