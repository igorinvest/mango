# The apps' version, MANGO_APP_VERSION, in a generated AppVersion.hpp. Only
# the files that include it recompile when it changes.
#
# Linux builds number themselves: MAJOR.MINOR from project(), then the
# number of commits, so each commit gets a higher version (dpkg and apt
# upgrade to it) without editing a file. CMake configures again after each
# commit or checkout, so the number keeps up. Elsewhere, or without git,
# it's PROJECT_VERSION.

set(MANGO_APP_VERSION "${PROJECT_VERSION}")

# Sets MANGO_APP_VERSION from the commit count, when there is one (not a
# copy without .git).
function(mango_version_from_git)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-list --count HEAD
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        OUTPUT_VARIABLE count OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE result ERROR_QUIET)
    if(result EQUAL 0 AND count MATCHES "^[0-9]+$")
        set(MANGO_APP_VERSION "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${count}" PARENT_SCOPE)
    endif()
endfunction()

# Configures again when HEAD moves: its reflog grows with every commit,
# checkout and pull.
function(mango_reconfigure_on_commit)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --absolute-git-dir
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        OUTPUT_VARIABLE git_dir OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE result ERROR_QUIET)
    if(result EQUAL 0 AND EXISTS "${git_dir}/logs/HEAD")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${git_dir}/logs/HEAD")
    endif()
endfunction()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Git QUIET)
    if(GIT_FOUND)
        mango_version_from_git()
        mango_reconfigure_on_commit()
    endif()
endif()
message(STATUS "Mango app version: ${MANGO_APP_VERSION}")

set(MANGO_GENERATED_DIR "${PROJECT_BINARY_DIR}/generated")
configure_file("${CMAKE_CURRENT_LIST_DIR}/AppVersion.hpp.in" "${MANGO_GENERATED_DIR}/AppVersion.hpp" @ONLY)
