set(AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR
    "${PROJECT_SOURCE_DIR}/apps/native-installer/src")

add_executable(AIFriendsNextUninstaller WIN32
    src/UninstallerApplication.cpp
    src/UninstallerApplication.h
    src/UninstallerMain.cpp
    src/UninstallerOperations.cpp
    src/UninstallerOperations.h
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}/CharacterHostProcess.cpp"
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}/CharacterHostProcess.h"
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}/InstallerFileOperations.cpp"
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}/InstallerFileOperations.h"
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}/InstallerPaths.cpp"
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}/InstallerPaths.h"
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}/InstallerRegistry.cpp"
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}/InstallerRegistry.h"
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}/InstallerShortcut.cpp"
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}/InstallerShortcut.h"
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}/InstallerTransaction.cpp"
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}/InstallerTransaction.h"
)

target_compile_features(AIFriendsNextUninstaller PRIVATE cxx_std_20)

target_include_directories(AIFriendsNextUninstaller PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${AIFRIENDS_INSTALLER_WIN32_SOURCE_DIR}"
)

target_compile_definitions(AIFriendsNextUninstaller PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(AIFriendsNextUninstaller PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        /EHsc
        /utf-8
    )
endif()

target_link_libraries(AIFriendsNextUninstaller PRIVATE
    AIFriendsInstallerCore
    AIFriendsProductVersion
    advapi32
    gdi32
    ole32
    shell32
    user32
    uuid
)

install(TARGETS AIFriendsNextUninstaller
    RUNTIME DESTINATION "."
)
