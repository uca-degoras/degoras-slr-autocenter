cmake_minimum_required(VERSION 3.31)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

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

target_include_directories(degoras_gui PRIVATE src)

target_link_libraries(degoras_gui PRIVATE Qt6::Widgets)

if(WIN32)
    set_target_properties(degoras_gui PROPERTIES WIN32_EXECUTABLE ON)
endif()