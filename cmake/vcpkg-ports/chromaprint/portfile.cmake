# vcpkg's chromaprint port, changed for Mango's mango-fingerprint tool: built
# without ffmpeg (the tool gets PCM that the bundled ffmpeg already decoded),
# so it keeps its bundled KissFFT (src/3rdparty), which vcpkg's port deletes,
# and uses Accelerate's vDSP on Apple platforms instead.
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO acoustid/chromaprint
    REF "v${VERSION}"
    SHA512 91d47ba733641065aa9aef30fe2825354bd76c07e74e3d8ac291b04b0d3dea31a7d80256736d0d8b627d596bae72dddc2252c8ec79931599571e989de9792a8d
    HEAD_REF master
    PATCHES
        pkgconfig-dependencies.diff
        pkgconfig-cxx-linkage.diff
        static-windows-dependencies.diff
)

if(VCPKG_TARGET_IS_OSX OR VCPKG_TARGET_IS_IOS)
    set(MANGO_FFT_LIB vdsp)
else()
    set(MANGO_FFT_LIB kissfft)
endif()

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DBUILD_TESTS=OFF
        -DBUILD_TOOLS=OFF
        -DFFT_LIB=${MANGO_FFT_LIB}
        -DCMAKE_DISABLE_FIND_PACKAGE_FFmpeg=ON
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME Chromaprint CONFIG_PATH "lib/cmake/Chromaprint")
vcpkg_fixup_pkgconfig()

if(VCPKG_LIBRARY_LINKAGE STREQUAL "static")
    vcpkg_replace_string("${CURRENT_PACKAGES_DIR}/include/chromaprint.h" "ifdef CHROMAPRINT_NODLL" "if 1")
endif()

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE.md")
