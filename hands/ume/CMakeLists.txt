cmake_minimum_required(VERSION 3.16)
project(framehands_ume LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
find_package(Threads REQUIRED)
find_package(ncnn CONFIG REQUIRED PATHS "${NCNN_ROOT}" NO_DEFAULT_PATH)

add_library(fh_ume SHARED engine.cpp
    "${UMEFRAME}/src/common/config.cpp"
    "${UMEFRAME}/src/common/json.cpp"
    "${UMEFRAME}/src/common/synthetic_hand.cpp"
    "${UMEFRAME}/src/backends/backend_factory.cpp"
    "${UMEFRAME}/src/backends/ort_session.cpp"
    "${UMEFRAME}/src/backends/ncnn_net.cpp"
    "${UMEFRAME}/src/backends/split_net.cpp"
    "${UMEFRAME}/src/backends/mediapipe/hand_fusion.cpp"
    "${UMEFRAME}/src/backends/mediapipe/mediapipe_backend.cpp"
    "${UMEFRAME}/src/backends/mediapipe/meta_det.cpp"
    "${UMEFRAME}/src/backends/mediapipe/mp_hands.cpp"
    "${UMEFRAME}/src/backends/umetrack/microgestures.cpp"
    "${UMEFRAME}/src/backends/umetrack/ume_geometry.cpp"
    "${UMEFRAME}/src/backends/umetrack/umetrack_backend.cpp")
target_include_directories(fh_ume PRIVATE "${UMEFRAME}/src" "${UMEFRAME}/include" "${ORT_INCLUDE}" "${NCNN_ROOT}/include")
target_compile_definitions(fh_ume PRIVATE FHT_WITH_ORT FHT_WITH_NCNN)
target_link_libraries(fh_ume PRIVATE "${ORT_LIBRARY}" ncnn Threads::Threads)
target_link_options(fh_ume PRIVATE -Wl,--no-undefined)
set_target_properties(fh_ume PROPERTIES CXX_VISIBILITY_PRESET hidden BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$ORIGIN")

add_executable(fh-ume-test engine_test.cpp)
target_link_libraries(fh-ume-test PRIVATE fh_ume "${ORT_LIBRARY}")
