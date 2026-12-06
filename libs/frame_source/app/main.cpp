// C++ INCLUDES
#include <cstdio>

// PROJECT INCLUDES
#include "frame_source/frame_source.hpp"
#include "common/frame.h"

int main()
{
    std::printf("%s\n", frame_source::hello_message().c_str());

    // Comprobación de que el include de dpot funciona: un Frame vacío de 16 bits.
    dpot::common::Frame frame;
    std::printf("Frame de prueba: %dx%d, %d bits\n", frame.width, frame.height, frame.bitDepth);

    return 0;
}