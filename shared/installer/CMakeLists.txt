add_library(AIFriendsInstallerCore STATIC
    DeltaPackage.cpp
    DeltaPackage.h
    ReleaseManifest.cpp
    ReleaseManifest.h
    InstallerSafetyPolicy.cpp
    InstallerSafetyPolicy.h
    InstallerProductModel.cpp
    InstallerProductModel.h
    PackageFormat.cpp
    PackageFormat.h
    PackageCompression.h
    PackageReader.cpp
    PackageReader.h
    PackageWriter.cpp
    PackageWriter.h
    Sha256.cpp
    Sha256.h
)

target_compile_features(AIFriendsInstallerCore PUBLIC cxx_std_20)

target_include_directories(AIFriendsInstallerCore PUBLIC
    "${PROJECT_SOURCE_DIR}/shared"
)

target_compile_definitions(AIFriendsInstallerCore PUBLIC
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(AIFriendsInstallerCore PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        /EHsc
        /utf-8
    )
endif()

target_link_libraries(AIFriendsInstallerCore PUBLIC
    bcrypt
    cabinet
)
