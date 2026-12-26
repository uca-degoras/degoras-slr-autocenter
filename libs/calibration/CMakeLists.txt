# Calibración por cámara: tipos y carga del JSON (docs/diseno/calibracion.md).

find_package(nlohmann_json CONFIG REQUIRED)

add_library(degoras_calibration STATIC
    src/load.cpp
    src/bind.cpp
)
add_library(degoras::calibration ALIAS degoras_calibration)

target_include_directories(degoras_calibration
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_features(degoras_calibration
    PUBLIC
        cxx_std_20
)

set_target_properties(degoras_calibration PROPERTIES
    CXX_EXTENSIONS OFF
)

target_compile_options(degoras_calibration
    PRIVATE
        -Wall -Wextra -Wpedantic
)

# nlohmann_json solo se usa dentro de load.cpp: no aparece en las cabeceras públicas.
target_link_libraries(degoras_calibration
    PUBLIC
        frame_source
        DegorasOpticalTracking
    PRIVATE
        nlohmann_json::nlohmann_json
)

# ----------------------------------------------------------------------------------------------------------------------
# Tests del módulo calibration (CTest)

if(BUILD_TESTING)
    # check.h (CHECK, CHECK_NEAR) es el de dpot, como en frame_source.
    set(CALIBRATION_TEST_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../dpot/testing/support" "${CMAKE_CURRENT_SOURCE_DIR}/tests")

    foreach(_name IN ITEMS UT_CalibrationLoad UT_CalibrationConfigFile UT_CalibrationBind UT_CalibrationSky UT_CalibrationCspad
                          UT_CalibrationBound UT_CalibrationPlane)
        add_executable(${_name} tests/${_name}.cpp)
        set_target_properties(${_name} PROPERTIES
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
        )
        target_compile_options(${_name} PRIVATE -Wall -Wextra -Wpedantic)
        target_link_libraries(${_name} PRIVATE degoras_calibration nlohmann_json::nlohmann_json)
        target_include_directories(${_name} PRIVATE ${CALIBRATION_TEST_INCLUDES})
        # Las rutas de los datos son relativas a la raíz del repositorio, se lance ctest desde donde se lance.
        add_test(NAME ${_name} COMMAND ${_name} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(${_name} PROPERTIES LABELS "unit" SKIP_RETURN_CODE 77)
    endforeach()

    # Ruta del JSON de calibraciones, relativa a la raíz del repositorio (los tests se ejecutan desde ella).
    foreach(_name IN ITEMS UT_CalibrationConfigFile UT_CalibrationBind UT_CalibrationSky UT_CalibrationCspad UT_CalibrationBound)
        target_compile_definitions(${_name} PRIVATE CALIBRATION_JSON_PATH="config/calibration.json")
    endforeach()
endif()
