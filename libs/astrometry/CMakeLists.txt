find_package(supernovas CONFIG REQUIRED)

add_library(astrometry STATIC
    src/horizontal_solver.cpp
)

target_include_directories(astrometry
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_features(astrometry
    PUBLIC
        cxx_std_20
)

set_target_properties(astrometry PROPERTIES
    CXX_EXTENSIONS OFF
)

target_link_libraries(astrometry
    PUBLIC
        DegorasOpticalTracking
    PRIVATE
        supernovas::core
)

# ----------------------------------------------------------------------------------------------------------------------
# Tests del módulo astrometry (CTest)

# Tests de horizontal_solver.cpp

add_executable(UT_Astrometry
    tests/UT_Astrometry.cpp
)
target_link_libraries(UT_Astrometry PRIVATE astrometry)
add_test(NAME UT_Astrometry COMMAND UT_Astrometry)
set_tests_properties(UT_Astrometry PROPERTIES LABELS "unit")

set(DPOT_CATALOGS_DIR "${CMAKE_SOURCE_DIR}/libs/dpot/data/catalogs" CACHE PATH "Ruta a catalogs (fk5)")
set(DPOT_IMAGES_DIR "${DPOT_DATA_DIR}/images" CACHE PATH "Ruta a la carpeta de imagenes PNG")

add_executable(IT_AstrometryVsDpot
    tests/IT_AstrometryVsDpot.cpp
)
target_link_libraries(IT_AstrometryVsDpot PRIVATE astrometry)
target_compile_definitions(IT_AstrometryVsDpot PRIVATE
    DPOT_CATALOGS_DIR="${DPOT_CATALOGS_DIR}"
    DPOT_IMAGES_DIR="${DPOT_IMAGES_DIR}"
)
add_test(NAME IT_AstrometryVsDpot COMMAND IT_AstrometryVsDpot)
set_tests_properties(IT_AstrometryVsDpot PROPERTIES
    LABELS "integration"
    SKIP_RETURN_CODE 77
)