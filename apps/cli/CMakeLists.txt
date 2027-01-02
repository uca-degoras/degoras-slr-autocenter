# CLI de volcado (formato_volcado.md).

add_executable(degoras-cli src/main.cpp src/dump.cpp src/adapters.cpp)
target_include_directories(degoras-cli PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(degoras-cli PRIVATE cxx_std_20)
set_target_properties(degoras-cli PROPERTIES CXX_EXTENSIONS OFF)
target_compile_options(degoras-cli PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(degoras-cli PRIVATE degoras::core)