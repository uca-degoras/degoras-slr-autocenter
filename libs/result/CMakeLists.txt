# Salida del seguimiento: tipos de estado (estados.md §11) y de resultado (contrato_salida.md §2), y su serialización
# a JSON (§3). Sin Qt.

find_package(nlohmann_json CONFIG REQUIRED)

add_library(degoras_result STATIC
    src/far_from_center.cpp
    src/serialize.cpp
)
add_library(degoras::result ALIAS degoras_result)

target_include_directories(degoras_result
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_features(degoras_result
    PUBLIC
        cxx_std_20
)

set_target_properties(degoras_result PROPERTIES
    CXX_EXTENSIONS OFF
)

target_compile_options(degoras_result
    PRIVATE
        -Wall -Wextra -Wpedantic
)

# nlohmann_json solo se usa dentro de serialize.cpp: no aparece en las cabeceras públicas.
# Los tipos de result llevan los de calibration (Deviation, estados) y los de frame_source (TimeQuality, FrameTime).
target_link_libraries(degoras_result
    PUBLIC
        degoras_calibration
        frame_source
    PRIVATE
        nlohmann_json::nlohmann_json
)

# ----------------------------------------------------------------------------------------------------------------------
# Tests del módulo result (CTest)

if(BUILD_TESTING)
    # check.h (CHECK, CHECK_NEAR) es el de dpot, como en frame_source y calibration.
    set(RESULT_TEST_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../dpot/testing/support" "${CMAKE_CURRENT_SOURCE_DIR}/tests")

    foreach(_name IN ITEMS UT_ResultExample UT_ResultTable UT_ResultRobust UT_ResultFarFromCenter)
        add_executable(${_name} tests/${_name}.cpp)
        set_target_properties(${_name} PROPERTIES
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
        )
        target_compile_options(${_name} PRIVATE -Wall -Wextra -Wpedantic)
        target_link_libraries(${_name} PRIVATE degoras_result nlohmann_json::nlohmann_json)
        target_include_directories(${_name} PRIVATE ${RESULT_TEST_INCLUDES})
        add_test(NAME ${_name} COMMAND ${_name} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(${_name} PROPERTIES LABELS "unit" SKIP_RETURN_CODE 77)
    endforeach()
endif()
