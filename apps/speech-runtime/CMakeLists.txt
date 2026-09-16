cmake_minimum_required(VERSION 3.24)
project(AIFriendsAsrRuntime VERSION 1.0.0 LANGUAGES C CXX)

# Deliberately a STANDALONE, opt-in build. The normal application build never
# visits this directory, fetches a dependency or requires a speech model.
if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "The practice ASR runtime requires a Windows x64 toolchain.")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW) # Preserve the static CRT in older upstream subprojects.
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(AIFRIENDS_WHISPER_SOURCE_DIR "" CACHE PATH "User-prepared clean whisper.cpp v1.8.3 Git checkout (offline)")
if(NOT EXISTS "${AIFRIENDS_WHISPER_SOURCE_DIR}/include/whisper.h")
    message(FATAL_ERROR "Prepare whisper.cpp v1.8.3 locally and set AIFRIENDS_WHISPER_SOURCE_DIR. No automatic download is provided.")
endif()
find_package(Git REQUIRED)
execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${AIFRIENDS_WHISPER_SOURCE_DIR}" rev-parse HEAD
    OUTPUT_VARIABLE asr_revision OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE asr_git_result)
if(NOT asr_git_result EQUAL 0 OR NOT asr_revision STREQUAL "2eeeba56e9edd762b4b38467bab96c2517163158")
    message(FATAL_ERROR "ASR source must be the pinned whisper.cpp v1.8.3 commit 2eeeba56e9edd762b4b38467bab96c2517163158.")
endif()
execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${AIFRIENDS_WHISPER_SOURCE_DIR}" status --porcelain --untracked-files=normal
    OUTPUT_VARIABLE asr_source_changes RESULT_VARIABLE asr_status_result)
if(NOT asr_status_result EQUAL 0 OR NOT asr_source_changes STREQUAL "")
    message(FATAL_ERROR "Use a clean, separate whisper.cpp checkout; do not modify the pinned dependency.")
endif()

# CPU baseline, statically linked ggml from the same pinned tree. No Python,
# CUDA, OpenMP, network server, SDL, ffmpeg, libcurl or external ggml dependency.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
foreach(flag WHISPER_BUILD_TESTS WHISPER_BUILD_EXAMPLES WHISPER_BUILD_SERVER WHISPER_CURL
    WHISPER_SDL2 WHISPER_FFMPEG WHISPER_OPENVINO WHISPER_COREML WHISPER_USE_SYSTEM_GGML
    GGML_CUDA GGML_VULKAN GGML_METAL GGML_SYCL GGML_OPENCL GGML_BLAS GGML_RPC GGML_OPENMP
    GGML_NATIVE GGML_BACKEND_DL GGML_CPU_ALL_VARIANTS GGML_CCACHE GGML_LLAMAFILE)
    set(${flag} OFF CACHE BOOL "" FORCE)
endforeach()
set(GGML_CPU ON CACHE BOOL "" FORCE)
# Portable x64 baseline. Acceleration is an explicit later build choice, not a
# hidden dependency switch; hardware latency still requires manual acceptance.
foreach(flag GGML_AVX GGML_AVX2 GGML_AVX_VNNI GGML_AVX512 GGML_AVX512_VBMI
    GGML_AVX512_VNNI GGML_AVX512_BF16 GGML_FMA GGML_F16C)
    set(${flag} OFF CACHE BOOL "" FORCE)
endforeach()
set(FETCHCONTENT_FULLY_DISCONNECTED ON CACHE BOOL "" FORCE)
add_subdirectory("${AIFRIENDS_WHISPER_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/whisper" EXCLUDE_FROM_ALL)

add_library(AIFriendsAsrRuntime SHARED PracticeAsrRuntime.cpp ../../shared/installer/Sha256.cpp)
target_include_directories(AIFriendsAsrRuntime PRIVATE ../../shared ../../shared/protocol)
target_compile_definitions(AIFriendsAsrRuntime PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(AIFriendsAsrRuntime PRIVATE whisper bcrypt)
if(MSVC)
    target_compile_options(AIFriendsAsrRuntime PRIVATE /W4 /permissive- /EHsc /utf-8)
endif()
set_target_properties(AIFriendsAsrRuntime PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>")
install(TARGETS AIFriendsAsrRuntime RUNTIME DESTINATION runtime/asr)
install(FILES "${AIFRIENDS_WHISPER_SOURCE_DIR}/LICENSE" DESTINATION runtime/asr/licenses RENAME whisper.cpp-LICENSE)
