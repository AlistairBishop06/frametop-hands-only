cmake_minimum_required(VERSION 3.22)
# Monado 25.0.0 uses the top-level project version for its generated utility code.
project(FrameHandsMercury VERSION 25.0.0 LANGUAGES C CXX)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
foreach(feature
    XRT_MODULE_COMPOSITOR XRT_MODULE_IPC
    XRT_MODULE_MONADO_CLI XRT_MODULE_MONADO_GUI XRT_MODULE_AUX_VIVE
    XRT_FEATURE_SLAM XRT_FEATURE_STEAMVR_PLUGIN XRT_BUILD_SAMPLES
    XRT_HAVE_OPENGL XRT_HAVE_OPENGLES XRT_HAVE_VULKAN XRT_HAVE_GST
    XRT_HAVE_DBUS XRT_HAVE_SYSTEMD XRT_HAVE_LIBUDEV XRT_HAVE_LIBUSB
    XRT_HAVE_JPEG XRT_HAVE_OPENVR)
    set(${feature} OFF CACHE BOOL "" FORCE)
endforeach()
# Monado's utility library uses generated bindings that depend on the OpenXR
# tracker headers. The OpenXR runtime target stays disabled with the compositor.
set(XRT_MODULE_OPENXR_STATE_TRACKER ON CACHE BOOL "" FORCE)
set(XRT_MODULE_MERCURY_HANDTRACKING ON CACHE BOOL "" FORCE)
set(GIT_DESC "v${PROJECT_VERSION}")
add_subdirectory("${MONADO_SOURCE}" monado EXCLUDE_FROM_ALL)
if(NOT TARGET t_ht_mercury)
    message(FATAL_ERROR "The Monado Mercury target is unavailable. Check OpenCV and ONNX Runtime.")
endif()

find_package(Eigen3 REQUIRED)
find_package(OpenCV REQUIRED CONFIG COMPONENTS core)
add_library(fh_mercury SHARED engine.cpp)
target_compile_features(fh_mercury PRIVATE cxx_std_20)
target_include_directories(fh_mercury SYSTEM PRIVATE "${ONNXRuntime_INCLUDE_DIR}")
target_link_libraries(fh_mercury PRIVATE t_ht_mercury Eigen3::Eigen opencv_core)
target_link_options(fh_mercury PRIVATE -Wl,--no-undefined -Wl,--exclude-libs,ALL)
set_target_properties(fh_mercury PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$ORIGIN")
install(TARGETS fh_mercury LIBRARY DESTINATION .)

add_executable(mercury-smoke EXCLUDE_FROM_ALL smoke.cpp)
target_link_libraries(mercury-smoke PRIVATE fh_mercury "${ONNXRuntime_LIBRARY}")
