cmake_minimum_required(VERSION 3.24)
project(AIFriendsVulkanBuildTools LANGUAGES CXX)
add_executable(glslc-adapter glslc-adapter.cpp)
target_compile_features(glslc-adapter PRIVATE cxx_std_17)
target_compile_definitions(glslc-adapter PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
set_target_properties(glslc-adapter PROPERTIES OUTPUT_NAME glslc
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../bin/$<0:>")
