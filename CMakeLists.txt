cmake_minimum_required(VERSION 3.24)

project(AIFriendsNext VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>")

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
add_subdirectory(apps/native-installer)
add_subdirectory(apps/native-uninstaller)
add_subdirectory(apps/native-packager)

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
