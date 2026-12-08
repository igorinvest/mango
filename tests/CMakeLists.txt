# The engine tests: cmake -DMANGO_BUILD_TESTS=ON, then ctest. Added from the
# root CMakeLists.txt.

# Every tests/*.cpp; *_<OS>.cpp only on that OS (see mango_keep_platform_sources).
file(GLOB MANGO_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
mango_keep_platform_sources(MANGO_TEST_SOURCES)

add_executable(MangoTests ${MANGO_TEST_SOURCES})
# Next to Mango, so the bundled ffmpeg is found the same way.
set_target_properties(MangoTests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_include_directories(MangoTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(MangoTests PRIVATE MangoCore)
mango_set_warnings(MangoTests)
# Test fixtures name only the fields a test cares about ({.name = "x"}) and
# leave the rest at their defaults.
target_compile_options(MangoTests PRIVATE
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-missing-designated-field-initializers>)

# Linux: the control socket and the instance lock, without an engine.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(MangoTests PRIVATE
        ${PROJECT_SOURCE_DIR}/app/control/ControlClient_Linux.cpp
        ${PROJECT_SOURCE_DIR}/app/control/ControlServer_Linux.cpp
        ${PROJECT_SOURCE_DIR}/app/control/ControlSocket_Linux.cpp
        ${PROJECT_SOURCE_DIR}/app/InstanceLock_Linux.cpp
        ${PROJECT_SOURCE_DIR}/app/console/ConsoleText.cpp
        ${PROJECT_SOURCE_DIR}/app/console/Output.cpp)
    target_include_directories(MangoTests PRIVATE
        ${PROJECT_SOURCE_DIR}/app
        ${MANGO_GENERATED_DIR})
endif()
add_dependencies(MangoTests Mango)

add_test(NAME MangoTests COMMAND MangoTests)
