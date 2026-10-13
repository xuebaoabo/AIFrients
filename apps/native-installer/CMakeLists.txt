add_executable(AIFriendsNextSetupStub WIN32
    src/CharacterHostProcess.cpp
    src/CharacterHostProcess.h
    src/InstallerApplication.cpp
    src/InstallerApplication.h
    src/InstallerFileOperations.cpp
    src/InstallerFileOperations.h
    src/InstallerMain.cpp
    src/InstallerPaths.cpp
    src/InstallerPaths.h
    src/InstallerPayload.cpp
    src/InstallerPayload.h
    src/InstallerRegistry.cpp
    src/InstallerRegistry.h
    src/InstallerShortcut.cpp
    src/InstallerShortcut.h
    src/InstallerTransaction.cpp
    src/InstallerTransaction.h
)

target_compile_features(AIFriendsNextSetupStub PRIVATE cxx_std_20)

target_include_directories(AIFriendsNextSetupStub PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(AIFriendsNextSetupStub PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(AIFriendsNextSetupStub PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        /EHsc
        /utf-8
    )
endif()

target_link_libraries(AIFriendsNextSetupStub PRIVATE
    AIFriendsInstallerCore
    AIFriendsProductVersion
    advapi32
    comctl32
    gdi32
    ole32
    shell32
    user32
    uuid
)
