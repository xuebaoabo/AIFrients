if(NOT WIN32)
    return()
endif()

find_program(AIFRIENDS_DEVELOPER_DOTNET_EXECUTABLE NAMES dotnet)
if(NOT AIFRIENDS_DEVELOPER_DOTNET_EXECUTABLE)
    set(AIFRIENDS_DEVELOPER_DOTNET_EXECUTABLE "dotnet")
endif()

set(developer_tools_output "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/developer-tools")

# Explicit developer build only. This app is never installed with the product.
add_custom_target(AIFriendsDeveloperTools
    COMMAND "${CMAKE_COMMAND}" -E env
        "DOTNET_CLI_UI_LANGUAGE=en-US" "VSLANG=1033"
        "${AIFRIENDS_DEVELOPER_DOTNET_EXECUTABLE}"
        "$<IF:$<CONFIG:Debug>,build,publish>"
        "${CMAKE_CURRENT_SOURCE_DIR}/AIFriendsDeveloperTools.csproj"
        --configuration "$<CONFIG>"
        --runtime win-x64
        --self-contained "$<IF:$<CONFIG:Debug>,false,true>"
        --output "${developer_tools_output}"
        --nologo
        "-p:AIFriendsProductVersion=${PROJECT_VERSION}"
        "-p:BaseOutputPath=${CMAKE_CURRENT_BINARY_DIR}/managed/"
        "-p:BaseIntermediateOutputPath=${CMAKE_CURRENT_BINARY_DIR}/obj/$<CONFIG>/"
    COMMENT "Building the independent WPF Developer Tools"
    VERBATIM
)
