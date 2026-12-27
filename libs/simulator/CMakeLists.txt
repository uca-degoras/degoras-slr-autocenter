# Simulador «en vivo» (docs/diseno/simulador.md): lectura anticipada con réplicas, incidencias por índice, bucle de la
# serie, escenario JSON y la fábrica que lo compone. Sin Qt.

find_package(nlohmann_json CONFIG REQUIRED)

add_library(degoras_simulator STATIC
    src/incident_source.cpp
    src/loop_source.cpp
    src/read_ahead_source.cpp
    src/scenario.cpp
    src/simulator.cpp
)
add_library(degoras::simulator ALIAS degoras_simulator)

target_include_directories(degoras_simulator
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_features(degoras_simulator
    PUBLIC
        cxx_std_20
)

set_target_properties(degoras_simulator PROPERTIES
    CXX_EXTENSIONS OFF
)

target_compile_options(degoras_simulator
    PRIVATE
        -Wall -Wextra -Wpedantic
)

# frame_source (FrameSource, PngSequenceSource, PacedSource) y mount_signal (señal de montura) en la interfaz pública.
# nlohmann_json solo se usa dentro de scenario.cpp, como en calibration. threads: hilos de lectura anticipada.
find_package(Threads REQUIRED)
target_link_libraries(degoras_simulator
    PUBLIC
        frame_source
        degoras_mount_signal
        Threads::Threads
    PRIVATE
        nlohmann_json::nlohmann_json
)

# ----------------------------------------------------------------------------------------------------------------------
# Tests del módulo simulator (CTest)

if(BUILD_TESTING)
    # check.h (CHECK, CHECK_NEAR) es el de dpot, como en las demás librerías.
    set(SIMULATOR_TEST_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../dpot/testing/support" "${CMAKE_CURRENT_SOURCE_DIR}/tests")

    foreach(_name IN ITEMS UT_SimulatorScenario UT_ReadAheadSource UT_IncidentSource UT_LoopSource UT_MakeSimulator)
        add_executable(${_name} tests/${_name}.cpp)
        set_target_properties(${_name} PROPERTIES
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
        )
        target_compile_options(${_name} PRIVATE -Wall -Wextra -Wpedantic)
        target_link_libraries(${_name} PRIVATE degoras_simulator Threads::Threads)
        target_include_directories(${_name} PRIVATE ${SIMULATOR_TEST_INCLUDES})
        # Los datos son relativos a la raíz del repositorio, se lance ctest desde donde se lance.
        add_test(NAME ${_name} COMMAND ${_name} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(${_name} PROPERTIES LABELS "unit" SKIP_RETURN_CODE 77)
    endforeach()

    # La integración con core::Pipeline y core::Session necesita degoras_core y la calibración real
    # (config/calibration.json, relativa a la raíz del repositorio).
    add_executable(IT_SimulatorPipeline tests/IT_SimulatorPipeline.cpp)
    set_target_properties(IT_SimulatorPipeline PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_options(IT_SimulatorPipeline PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(IT_SimulatorPipeline PRIVATE degoras_simulator degoras_core Threads::Threads)
    target_include_directories(IT_SimulatorPipeline PRIVATE ${SIMULATOR_TEST_INCLUDES})
    add_test(NAME IT_SimulatorPipeline COMMAND IT_SimulatorPipeline WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(IT_SimulatorPipeline PROPERTIES LABELS "unit" SKIP_RETURN_CODE 77)
endif()
