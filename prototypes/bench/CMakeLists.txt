# Benchmarks de tiempo (no son tests de ctest: se ejecutan a mano). Ver el registro de experimentos.
# Requiere que el target DegorasOpticalTracking y la variable DPOT_DATA_DIR existan ya en este punto.

if(NOT DEFINED DPOT_DATA_DIR)
    message(FATAL_ERROR "prototypes/bench: DPOT_DATA_DIR no esta definida (la fija el CMakeLists raiz).")
endif()

add_executable(BM_SolveRasa BM_SolveRasa.cpp bench_timing.hpp)
target_include_directories(BM_SolveRasa PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(BM_SolveRasa PRIVATE DegorasOpticalTracking)
target_compile_definitions(BM_SolveRasa PRIVATE DPOT_DATA_DIR="${DPOT_DATA_DIR}")
