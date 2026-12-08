# Copies vcpkg's ffmpeg tools next to Mango after each build. Included from
# CMakeLists.txt when MANGO_BUNDLE_FFMPEG is ON.
#
# Expected layout:
#
# Mango
# ├── Mango
# ├── ffmpeg
# ├── ffprobe
# └── mango-fingerprint  (built in CMakeLists.txt, see MangoFingerprint)
#
# Sets MANGO_BUNDLED_FFMPEG_LIBS: the shared libraries copied with ffmpeg,
# which the Linux packages install too.

set(MANGO_BUNDLED_FFMPEG_LIBS "")

# Where vcpkg put the ffmpeg tools: in the build folder, or in an external
# vcpkg_installed folder.
function(mango_find_ffmpeg_tools_dir outVar)
    set(dir "${CMAKE_BINARY_DIR}/vcpkg_installed/${VCPKG_TARGET_TRIPLET}/tools/ffmpeg")
    if(NOT EXISTS "${dir}/ffmpeg${CMAKE_EXECUTABLE_SUFFIX}" AND DEFINED _VCPKG_INSTALLED_DIR)
        set(dir "${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/ffmpeg")
    endif()
    set(${outVar} "${dir}" PARENT_SCOPE)
endfunction()

# Copies one file into Mango's folder after Mango builds.
function(mango_copy_next_to_mango file)
    get_filename_component(name "${file}" NAME)
    add_custom_command(
        TARGET Mango
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${file}"
            "$<TARGET_FILE_DIR:Mango>/${name}"
        COMMENT "Copying bundled ${name}..."
    )
endfunction()

# ffmpeg's VAAPI encoder links libva, which only builds as a shared library.
# Copy it next to ffmpeg, whose $ORIGIN rpath finds it there.
function(mango_copy_ffmpeg_shared_libs toolsDir)
    get_filename_component(libDir "${toolsDir}/../../lib" ABSOLUTE)
    set(copied "")
    foreach(lib libva.so.2 libva-drm.so.2)
        if(EXISTS "${libDir}/${lib}")
            mango_copy_next_to_mango("${libDir}/${lib}")
            list(APPEND copied "${lib}")
        endif()
    endforeach()
    set(MANGO_BUNDLED_FFMPEG_LIBS ${copied} PARENT_SCOPE)
endfunction()

# macOS and Windows have no other ffmpeg: the build would run but couldn't
# play anything. Linux can still use the system one.
function(mango_report_missing_ffmpeg toolsDir)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(level WARNING)
    else()
        set(level FATAL_ERROR)
    endif()
    message(${level}
        "FFmpeg tools not found in ${toolsDir}. "
        "Enable ffmpeg tools feature in vcpkg."
    )
endfunction()

if(DEFINED VCPKG_TARGET_TRIPLET)
    mango_find_ffmpeg_tools_dir(MANGO_FFMPEG_TOOLS_DIR)
    set(MANGO_FFMPEG_EXE "${MANGO_FFMPEG_TOOLS_DIR}/ffmpeg${CMAKE_EXECUTABLE_SUFFIX}")
    set(MANGO_FFPROBE_EXE "${MANGO_FFMPEG_TOOLS_DIR}/ffprobe${CMAKE_EXECUTABLE_SUFFIX}")

    if(EXISTS "${MANGO_FFMPEG_EXE}")
        mango_copy_next_to_mango("${MANGO_FFMPEG_EXE}")
        if(EXISTS "${MANGO_FFPROBE_EXE}")
            mango_copy_next_to_mango("${MANGO_FFPROBE_EXE}")
        endif()
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            mango_copy_ffmpeg_shared_libs("${MANGO_FFMPEG_TOOLS_DIR}")
        endif()
    else()
        mango_report_missing_ffmpeg("${MANGO_FFMPEG_TOOLS_DIR}")
    endif()
endif()
