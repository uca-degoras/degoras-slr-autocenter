# Núcleo: máquina de estados del seguimiento (estados.md), pipeline por fotograma (arquitectura.md §4) y sesión con su hilo
# de procesado (§6). Sin Qt.

add_library(degoras_core STATIC
    src/pipeline.cpp
    src/result_sink.cpp
    src/satellite/image_ops.cpp
    src/satellite/mc585.cpp
    src/satellite/mc585_ops.cpp
    src/satellite/rasa.cpp
    src/satellite/rasa_beam.cpp
    src/satellite/rasa_field.cpp
    src/satellite/rasa_regions.cpp
    src/satellite/satellite_detector.cpp
    src/session.cpp
    src/tracking_machine.cpp
)
add_library(degoras::core ALIAS degoras_core)

target_include_directories(degoras_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_features(degoras_core
    PUBLIC
        cxx_std_20
)

set_target_properties(degoras_core PROPERTIES
    CXX_EXTENSIONS OFF
)

target_compile_options(degoras_core
    PRIVATE
        -Wall -Wextra -Wpedantic
)

# Los tipos de entrada y salida (StepInput, StepResult, ...) viven en result (arquitectura.md D7). El pipeline lee la señal de
# montura de mount_signal; la fuente (frame_source) y la calibración llegan a través de result.
# Solo std::thread, std::mutex y std::condition_variable (arquitectura.md §6, D9): sin dependencias nuevas.
find_package(Threads REQUIRED)
target_link_libraries(degoras_core
    PUBLIC
        degoras_result
        degoras_mount_signal
        Threads::Threads
)

# Filtros y ampliación de los detectores de satélite (src/satellite). Privada: no sale en las cabeceras públicas.
find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc)
target_link_libraries(degoras_core PRIVATE opencv_imgproc)

# ----------------------------------------------------------------------------------------------------------------------
# Tests del módulo core (CTest)

if(BUILD_TESTING)
    # check.h (CHECK, CHECK_NEAR) es el de dpot, como en las demás librerías.
    set(CORE_TEST_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../dpot/testing/support" "${CMAKE_CURRENT_SOURCE_DIR}/tests")

    foreach(_name IN ITEMS UT_TrackingTransitions UT_TrackingScenarios UT_TrackingRobust IT_TrackingMountSignal
                          IT_PipelineSequence IT_PipelineCalibration IT_PipelineFaults IT_PipelineBeam IT_PipelineReset
                          IT_SessionFlow IT_SessionStop IT_SessionSinks IT_SessionFaults IT_SessionTiming)
        add_executable(${_name} tests/${_name}.cpp)
        set_target_properties(${_name} PROPERTIES
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
        )
        target_compile_options(${_name} PRIVATE -Wall -Wextra -Wpedantic)
        target_link_libraries(${_name} PRIVATE degoras_core)
        target_include_directories(${_name} PRIVATE ${CORE_TEST_INCLUDES})
        add_test(NAME ${_name} COMMAND ${_name} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(${_name} PROPERTIES LABELS "unit" SKIP_RETURN_CODE 77)
    endforeach()

    # Las pruebas del pipeline y de la integración con la señal de montura usan MemoryFrameSource (frame_source, que ya
    # llega por result) y las señales simuladas de mount_signal (que llega por degoras_core). Los datos de calibración son
    # config/calibration.json, relativo a la raíz del repositorio (el WORKING_DIRECTORY de los tests).
    foreach(_name IN ITEMS IT_PipelineSequence IT_PipelineCalibration IT_PipelineFaults IT_PipelineBeam IT_PipelineReset
                          IT_SessionFlow IT_SessionStop IT_SessionSinks IT_SessionFaults IT_SessionTiming)
        target_compile_definitions(${_name} PRIVATE CALIBRATION_JSON_PATH="config/calibration.json")
    endforeach()

    # Tests del modo satélite contra los valores del prototipo de Python (tests/data/satelite, en JSON). Incluyen las
    # cabeceras internas de src/. nlohmann_json ya lo usa libs/calibration.
    find_package(nlohmann_json CONFIG REQUIRED)
    foreach(_name IN ITEMS
            UT_SatelliteImageOps
            UT_SatelliteRasa
            UT_SatelliteRobust
            UT_Satellite585
            IT_PipelineSatellite)
        add_executable(${_name} tests/${_name}.cpp)
        set_target_properties(${_name} PROPERTIES
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
        )
        target_compile_options(${_name} PRIVATE -Wall -Wextra -Wpedantic)
        target_link_libraries(${_name} PRIVATE degoras_core nlohmann_json::nlohmann_json)
        target_include_directories(${_name} PRIVATE ${CORE_TEST_INCLUDES} "${CMAKE_CURRENT_SOURCE_DIR}/src")
        add_test(NAME ${_name} COMMAND ${_name} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(${_name} PROPERTIES LABELS "unit")
    endforeach()
    target_compile_definitions(IT_PipelineSatellite PRIVATE CALIBRATION_JSON_PATH="config/calibration.json")
endif()
