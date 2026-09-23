cmake_minimum_required(VERSION 3.24)

# Keep resource-only builds current without reopening unchanged media for write:
# the running player may hold those files with read sharing only. This uses the
# content comparison available since CMake 3.21, not newer directory-copy flags.
if(NOT DEFINED SOURCE_DIR OR NOT IS_DIRECTORY "${SOURCE_DIR}")
    message(FATAL_ERROR "Asset source directory does not exist: ${SOURCE_DIR}")
endif()
if(NOT DEFINED DESTINATION_DIR OR DESTINATION_DIR STREQUAL "")
    message(FATAL_ERROR "An asset destination directory is required")
endif()

function(copy_changed_asset_directory asset_relative_directory)
    set(asset_source_directory "${SOURCE_DIR}/${asset_relative_directory}")
    file(MAKE_DIRECTORY "${DESTINATION_DIR}/${asset_relative_directory}")
    file(GLOB asset_entries LIST_DIRECTORIES true
        RELATIVE "${asset_source_directory}" "${asset_source_directory}/*")
    foreach(asset_entry IN LISTS asset_entries)
        # Skip only the installer's known unpublished paths, before descending
        # into private staging directories that a normal user cannot read.
        if(asset_entry MATCHES "^\\.install-" OR asset_entry STREQUAL ".install.lock"
            OR asset_entry MATCHES "^\\.asset-publish-.*\\.tmp$")
            continue()
        endif()
        set(asset_relative "${asset_relative_directory}${asset_entry}")
        set(asset_source "${SOURCE_DIR}/${asset_relative}")
        set(asset_destination "${DESTINATION_DIR}/${asset_relative}")
        if(IS_DIRECTORY "${asset_source}")
            copy_changed_asset_directory("${asset_relative}/")
        else()
            file(COPY_FILE "${asset_source}" "${asset_destination}"
                ONLY_IF_DIFFERENT RESULT asset_copy_result)
            if(NOT asset_copy_result STREQUAL "0")
                message(FATAL_ERROR
                    "Cannot synchronize asset '${asset_relative}': ${asset_copy_result}\n"
                    "Source: ${asset_source}\nDestination: ${asset_destination}")
            endif()
        endif()
    endforeach()
endfunction()

copy_changed_asset_directory("")
