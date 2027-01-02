# Bancos de medida (no son tests). Se compilan solo con -DDEGORAS_BUILD_BENCH=ON (desactivado por defecto) y no
# se registran en ctest: se lanzan a mano y su resultado se anota en docs/experimentos/.

add_executable(BM_LecturaPng BM_LecturaPng.cpp)
set_target_properties(BM_LecturaPng PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_compile_options(BM_LecturaPng PRIVATE -Wall -Wextra -Wpedantic)
# stb es la librería que dpot usa para decodificar PNG (thirdparty/stb): se enlaza aquí solo para separar el
# tiempo de decodificar del de leer el fichero. No se modifica ni se usa desde ningún módulo del producto.
target_link_libraries(BM_LecturaPng PRIVATE frame_source DegorasOpticalTracking stb)

# BM_ReadAhead: rendimiento de la lectura anticipada del simulador con series reales (libs/simulator).
add_executable(BM_ReadAhead BM_ReadAhead.cpp)
set_target_properties(BM_ReadAhead PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_compile_options(BM_ReadAhead PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(BM_ReadAhead PRIVATE degoras_simulator)

# BM_DeteccionSatelite: detector de satélite de core sobre una serie de PNG, para compararlo con el prototipo de Python
# (prototipo_satelite/pruebas/comparar_cpp.py).
find_package(nlohmann_json CONFIG REQUIRED)
add_executable(BM_DeteccionSatelite BM_DeteccionSatelite.cpp)
set_target_properties(BM_DeteccionSatelite PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_compile_options(BM_DeteccionSatelite PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(BM_DeteccionSatelite PRIVATE degoras_core nlohmann_json::nlohmann_json)
