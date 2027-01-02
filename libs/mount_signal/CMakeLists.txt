# Señales externas: señal de montura y laser_firing (senales_externas.md). Sin Qt.

add_library(degoras_mount_signal STATIC
    src/message_core.cpp
    src/mount_signal.cpp
    src/script_core.cpp
    src/signal_core.cpp
)
add_library(degoras::mount_signal ALIAS degoras_mount_signal)

target_include_directories(degoras_mount_signal
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_features(degoras_mount_signal
    PUBLIC
        cxx_std_20
)

set_target_properties(degoras_mount_signal PROPERTIES
    CXX_EXTENSIONS OFF
)

target_compile_options(degoras_mount_signal
    PRIVATE
        -Wall -Wextra -Wpedantic
)

# Depende de result (tipos de estado de tracking), que a su vez trae frame_source (FrameTime). threads: el estado
# compartido entre el hilo del transporte o de la GUI y el de procesado va con std::mutex y std::atomic.
find_package(Threads REQUIRED)
target_link_libraries(degoras_mount_signal
    PUBLIC
        degoras_result
    PRIVATE
        Threads::Threads
)

# ----------------------------------------------------------------------------------------------------------------------
# Tests del módulo mount_signal (CTest)

if(BUILD_TESTING)
    # check.h (CHECK, CHECK_NEAR) es el de dpot, como en frame_source, calibration y result.
    set(MOUNT_SIGNAL_TEST_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../dpot/testing/support" "${CMAKE_CURRENT_SOURCE_DIR}/tests")

    foreach(_name IN ITEMS UT_MountSignalLink UT_MountSignalWindow UT_MountSignalScript UT_MountSignalRobust)
        add_executable(${_name} tests/${_name}.cpp)
        set_target_properties(${_name} PROPERTIES
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
        )
        target_compile_options(${_name} PRIVATE -Wall -Wextra -Wpedantic)
        target_link_libraries(${_name} PRIVATE degoras_mount_signal Threads::Threads)
        target_include_directories(${_name} PRIVATE ${MOUNT_SIGNAL_TEST_INCLUDES})
        add_test(NAME ${_name} COMMAND ${_name} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(${_name} PROPERTIES LABELS "unit" SKIP_RETURN_CODE 77)
    endforeach()
endif()
