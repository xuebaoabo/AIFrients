cmake_minimum_required(VERSION 3.24)

project(AIFriendsNext VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    if(CMAKE_GENERATOR MATCHES "Ninja")
        # CMake's standard probe decodes localized output with ENCODING AUTO;
        # Ninja matches raw bytes. Preserve the compiler's actual prefix, even
        # when the requested English UI is unavailable and MSVC falls back.
        list(PREPEND CMAKE_CXX_COMPILER_LAUNCHER
            "${CMAKE_COMMAND}" "-E" "env" "VSLANG=1033")
        set(aifriends_includes_probe "${CMAKE_BINARY_DIR}/CMakeFiles/AIFriendsShowIncludes")
        file(MAKE_DIRECTORY "${aifriends_includes_probe}")
        file(WRITE "${aifriends_includes_probe}/probe.h" "// Header dependency probe.\n")
        file(WRITE "${aifriends_includes_probe}/probe.cpp" "#include \"probe.h\"\n")
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env VSLANG=1033
                "${CMAKE_CXX_COMPILER}" /nologo /showIncludes /c probe.cpp /Foprobe.obj
            WORKING_DIRECTORY "${aifriends_includes_probe}"
            OUTPUT_VARIABLE aifriends_includes_output
            ERROR_VARIABLE aifriends_includes_error
            RESULT_VARIABLE aifriends_includes_result
            ENCODING NONE
        )
        if(NOT aifriends_includes_result EQUAL 0
            OR NOT aifriends_includes_output MATCHES "(^|\n)([^\r\n]+:[ \t]+)[A-Za-z]:[\\\\/]")
            message(FATAL_ERROR "Cannot detect the raw MSVC header dependency prefix: ${aifriends_includes_error}")
        endif()
        set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_2}")
        set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_CXX_CL_SHOWINCLUDES_PREFIX}")
    endif()
endif()

set(AIFRIENDS_RUNTIME_OUTPUT_ROOT "" CACHE PATH "Optional existing runtime directory for isolated incremental delivery")
if(AIFRIENDS_RUNTIME_OUTPUT_ROOT)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${AIFRIENDS_RUNTIME_OUTPUT_ROOT}/$<CONFIG>")
else()
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>")
endif()

set(AIFRIENDS_GENERATED_INCLUDE_DIR "${PROJECT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${AIFRIENDS_GENERATED_INCLUDE_DIR}")

configure_file(
    "${PROJECT_SOURCE_DIR}/cmake/Version.h.in"
    "${AIFRIENDS_GENERATED_INCLUDE_DIR}/Version.h"
    @ONLY
)

add_library(AIFriendsProductVersion INTERFACE)
target_include_directories(AIFriendsProductVersion INTERFACE
    "${AIFRIENDS_GENERATED_INCLUDE_DIR}"
)

if(WIN32)
    enable_language(RC)
endif()

function(aifriends_configure_product_executable target file_description original_filename)
    if(NOT TARGET "${target}")
        message(FATAL_ERROR "Cannot configure missing product target: ${target}")
    endif()

    target_link_libraries("${target}" PRIVATE AIFriendsProductVersion)

    if(MSVC)
        target_link_options("${target}" PRIVATE
            "/MANIFESTUAC:level='asInvoker' uiAccess='false'"
        )
    endif()

    if(WIN32)
        set(AIFRIENDS_RESOURCE_FILE_DESCRIPTION "${file_description}")
        set(AIFRIENDS_RESOURCE_ORIGINAL_FILENAME "${original_filename}")
        set(resource_path "${AIFRIENDS_GENERATED_INCLUDE_DIR}/${target}.Version.rc")
        configure_file(
            "${PROJECT_SOURCE_DIR}/cmake/WindowsVersionInfo.rc.in"
            "${resource_path}"
            @ONLY
        )
        target_sources("${target}" PRIVATE "${resource_path}")
    endif()
endfunction()

add_subdirectory(shared/installer)
add_subdirectory(apps/character-host)
add_subdirectory(apps/control-center)
add_subdirectory(apps/developer-tools)
add_subdirectory(apps/native-installer)
add_subdirectory(apps/native-uninstaller)
add_subdirectory(apps/native-packager)

set(AIFRIENDS_TTS_PAYLOAD_ROOT "" CACHE PATH
    "Prepared application-private Python, parity algorithms, voice and licenses; model is external")
if(AIFRIENDS_TTS_PAYLOAD_ROOT)
    get_filename_component(
        AIFRIENDS_TTS_PAYLOAD_ROOT_ABSOLUTE
        "${AIFRIENDS_TTS_PAYLOAD_ROOT}"
        ABSOLUTE
    )
    if(NOT IS_DIRECTORY "${AIFRIENDS_TTS_PAYLOAD_ROOT_ABSOLUTE}")
        message(FATAL_ERROR
            "AIFRIENDS_TTS_PAYLOAD_ROOT is not a prepared directory: "
            "${AIFRIENDS_TTS_PAYLOAD_ROOT_ABSOLUTE}")
    endif()
    if(EXISTS "${AIFRIENDS_TTS_PAYLOAD_ROOT_ABSOLUTE}/runtime/tts/models")
        message(FATAL_ERROR "Old bundled-model staging detected. Re-run prepare-tts-payload.ps1 for external models.")
    endif()
    install(DIRECTORY "${AIFRIENDS_TTS_PAYLOAD_ROOT_ABSOLUTE}/runtime/python/"
        DESTINATION "runtime/python"
    )
    install(DIRECTORY "${AIFRIENDS_TTS_PAYLOAD_ROOT_ABSOLUTE}/runtime/tts/benchmark/"
        DESTINATION "runtime/tts/benchmark"
    )
    install(DIRECTORY "${AIFRIENDS_TTS_PAYLOAD_ROOT_ABSOLUTE}/runtime/tts/voices/"
        DESTINATION "runtime/tts/voices"
    )
    install(DIRECTORY "${AIFRIENDS_TTS_PAYLOAD_ROOT_ABSOLUTE}/licenses/"
        DESTINATION "licenses"
    )
    install(FILES "${AIFRIENDS_TTS_PAYLOAD_ROOT_ABSOLUTE}/payload-manifest.json"
        DESTINATION "."
    )
endif()

aifriends_configure_product_executable(
    AIFriendsCharacterHost
    "AI Friends Next Character Host"
    "AIFriendsCharacterHost.exe"
)

aifriends_configure_product_executable(
    AIFriendsNextSetupStub
    "AI Friends Next Setup"
    "AIFriendsNext-Setup-${PROJECT_VERSION}.exe"
)

aifriends_configure_product_executable(
    AIFriendsNextUninstaller
    "AI Friends Next Uninstaller"
    "AIFriendsNextUninstaller.exe"
)
