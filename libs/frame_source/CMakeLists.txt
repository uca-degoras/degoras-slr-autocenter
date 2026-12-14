cmake_minimum_required(VERSION 3.31)

project(frame_source VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

#set(CMAKE_CXX_STANDARD 20)          # Según el contrato. Confirmar con Juan (dpot usa C++17).
#set(CMAKE_CXX_STANDARD_REQUIRED ON)
#set(CMAKE_CXX_EXTENSIONS OFF)

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

# OpenCV (vcpkg, triplete ucrt64). Para clang64 cambia "ucrt" por "clang".
#list(APPEND CMAKE_PREFIX_PATH "S:/vcpkg/installed/x64-mingw-ucrt-dynamic-release")
find_package(OpenCV 4 REQUIRED COMPONENTS core)

# dpot: se construye desde aquí si el proyecto raíz no la ha añadido ya.
if(NOT TARGET DegorasOpticalTracking)
    # Sus tests (UT_*, IT_*, FA_*) no son tuyos: desactivados para no ejecutar nada fuera de tu carpeta.
    set(DPOT_BUILD_TESTING OFF CACHE BOOL "Tests de dpot (desactivados desde frame_source)" FORCE)

    # Si algún día se activan, sus datos y su índice se quedan dentro de frame_source.
    set(DPOT_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/dpot_data" CACHE PATH "Datos de dpot" FORCE)

    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../dpot ${CMAKE_BINARY_DIR}/dpot)
endif()

# ----------------------------------------------------------------------------------------------------------------------
# LIBRERÍA

file(GLOB_RECURSE FRAME_SOURCE_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)

add_library(frame_source STATIC ${FRAME_SOURCE_FILES})

# C++20 solo para compilar la librería: el uso de C++20 está en los .cpp,
# no en las cabeceras públicas, así que no se impone a quien la enlace.
target_compile_features(frame_source PRIVATE cxx_std_20)
set_target_properties(frame_source PROPERTIES
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF)

target_include_directories(frame_source PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(frame_source PUBLIC DegorasOpticalTracking opencv_core Threads::Threads)
target_compile_options(frame_source PRIVATE -Wall -Wextra -Wpedantic)

# ----------------------------------------------------------------------------------------------------------------------
# PROGRAMA DE PRUEBA (hello world)

add_executable(frame_source_hello ${CMAKE_CURRENT_SOURCE_DIR}/app/main.cpp)
target_link_libraries(frame_source_hello PRIVATE frame_source)

# ---------------------------------------------------------------------------------------------------------------------
# TESTS

# Sin enable_testing(), ctest no ve ningún test aunque BUILD_TESTING esté a ON.
enable_testing()

if(BUILD_TESTING)
    set(FRAME_SOURCE_TEST_INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/../dpot/testing/support)

    file(GLOB FRAME_SOURCE_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/UT_*.cpp)
    foreach(_test_src IN LISTS FRAME_SOURCE_TESTS)
        get_filename_component(_name ${_test_src} NAME_WE)
        add_executable(${_name} ${_test_src})
        set_target_properties(${_name} PROPERTIES
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF)
        target_link_libraries(${_name} PRIVATE frame_source)
        target_include_directories(${_name} PRIVATE ${FRAME_SOURCE_TEST_INCLUDES})
        # Las rutas de los datos son relativas a frame_source, sea cual sea el directorio desde el que se lance ctest
        add_test(NAME ${_name} COMMAND ${_name} WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
        set_tests_properties(${_name} PROPERTIES SKIP_RETURN_CODE 77)
    endforeach()
endif()