// C++ INCLUDES
#include <string>

// THIRD PARTY INCLUDES
#include <opencv2/core.hpp>   // OpenCV: cv::Mat, usado en Frame::view()

// PROJECT INCLUDES
#include "frame_source/frame_source.hpp"

// NAMESPACES
namespace frame_source
{

std::string hello_message()
{
    return "Hello World desde frame_source";
}

} // namespace frame_source