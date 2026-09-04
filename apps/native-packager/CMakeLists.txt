add_executable(AIFriendsNextPackager
    src/PackagerMain.cpp
)

target_compile_features(AIFriendsNextPackager PRIVATE cxx_std_20)

target_compile_definitions(AIFriendsNextPackager PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(AIFriendsNextPackager PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        /EHsc
        /utf-8
    )
endif()

target_link_libraries(AIFriendsNextPackager PRIVATE
    AIFriendsInstallerCore
)
