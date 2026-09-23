if(NOT WIN32)
    return()
endif()

# Keep the native host independently buildable even without the .NET SDK.
find_program(AIFRIENDS_DOTNET_EXECUTABLE NAMES dotnet)
if(NOT AIFRIENDS_DOTNET_EXECUTABLE)
    set(AIFRIENDS_DOTNET_EXECUTABLE "dotnet")
endif()

set(control_center_output "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/control-center")

# Debug needs the developer's Desktop Runtime; every other configuration
# publishes a complete Windows x64 runtime for installation.
add_custom_target(AIFriendsControlCenter ALL
    # MSBuild's native custom-build wrapper can decode dotnet's redirected
    # UTF-8 Chinese output using the Windows legacy code page. Keep this child
    # toolchain's diagnostics in English, which survives both encodings; this
    # does not change the terminal code page or the application's UI language.
    COMMAND "${CMAKE_COMMAND}" -E env
        "DOTNET_CLI_UI_LANGUAGE=en-US" "VSLANG=1033"
        "${AIFRIENDS_DOTNET_EXECUTABLE}"
        "$<IF:$<CONFIG:Debug>,build,publish>"
        "${CMAKE_CURRENT_SOURCE_DIR}/AIFriendsControlCenter.csproj"
        --configuration "$<CONFIG>"
        --runtime win-x64
        --self-contained "$<IF:$<CONFIG:Debug>,false,true>"
        --output "${control_center_output}"
        --nologo
        "-p:AIFriendsProductVersion=${PROJECT_VERSION}"
        "-p:BaseOutputPath=${CMAKE_CURRENT_BINARY_DIR}/managed/"
        "-p:BaseIntermediateOutputPath=${CMAKE_CURRENT_BINARY_DIR}/obj/$<CONFIG>/"
    COMMENT "Building the independent WPF Control Center"
    VERBATIM
)

# Preserve all runtime files, satellite assemblies and native WPF dependencies.
install(DIRECTORY "${control_center_output}/"
    DESTINATION "control-center"
)
