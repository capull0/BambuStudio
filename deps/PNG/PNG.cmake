if (APPLE)
    # Only disable NEON extension for Apple ARM builds, leave it enabled for Raspberry PI.
    set(_disable_neon_extension "-DPNG_ARM_NEON=off")
    # On macOS libm is part of libSystem — there is no separate libm.dylib.
    # libpng's find_library(M_LIBRARY m) returns NOTFOUND which causes a CMake
    # generate error. Force it to empty so no -lm is appended.
    set(_macos_m_library "-DM_LIBRARY=")
    # Force libpng to use the deps-built zlib, not any system/MacPorts zlib.
    # Without this, the MacPorts /opt/local/include appears first in libpng's
    # include search path, causing it to pick up the system pnglibconf.h
    # (without the prusaslicer_ prefix) instead of our generated one.
    set(_zlib_override
        "-DZLIB_INCLUDE_DIR=${DESTDIR}/usr/local/include"
        "-DZLIB_LIBRARY=${DESTDIR}/usr/local/lib/libz.a"
    )
else ()
    set(_disable_neon_extension "")
    set(_macos_m_library "")
    set(_zlib_override "")
endif ()

if(APPLE AND IS_CROSS_COMPILE)
# TODO: check if it doesn't create problem when compiling from arm to x86_64
    bambustudio_add_cmake_project(PNG 
        GIT_REPOSITORY https://github.com/glennrp/libpng.git 
        GIT_TAG v1.6.35
        DEPENDS ${ZLIB_PKG}
        PATCH_COMMAND       ${GIT_EXECUTABLE} checkout -f -- . && git clean -df &&
                            ${GIT_EXECUTABLE} apply --whitespace=fix ${CMAKE_CURRENT_LIST_DIR}/macos-arm64.patch ${CMAKE_CURRENT_LIST_DIR}/0002-clang19-macos.patch
        CMAKE_ARGS
            -DPNG_SHARED=OFF
            -DPNG_STATIC=ON
            -DPNG_PREFIX=prusaslicer_
            -DPNG_TESTS=OFF
            -DDISABLE_DEPENDENCY_TRACKING=OFF
            ${_disable_neon_extension}
            ${_macos_m_library}
            ${_zlib_override}
    )
else ()
set(_patch_step "")
    if (APPLE)
        set(_patch_step PATCH_COMMAND ${PATCH_CMD} ${CMAKE_CURRENT_LIST_DIR}/PNG.patch ${CMAKE_CURRENT_LIST_DIR}/0002-clang19-macos.patch)
    endif ()
    bambustudio_add_cmake_project(PNG 
        # GIT_REPOSITORY https://github.com/glennrp/libpng.git 
        # GIT_TAG v1.6.35
        URL https://github.com/glennrp/libpng/archive/refs/tags/v1.6.35.zip
        URL_HASH SHA256=3d22d46c566b1761a0e15ea397589b3a5f36ac09b7c785382e6470156c04247f
        DEPENDS ${ZLIB_PKG}
        "${_patch_step}"
        CMAKE_ARGS
            -DPNG_SHARED=OFF
            -DPNG_STATIC=ON
            -DPNG_PREFIX=prusaslicer_
            -DPNG_TESTS=OFF
            -DDISABLE_DEPENDENCY_TRACKING=OFF
            ${_disable_neon_extension}
            ${_macos_m_library}
            ${_zlib_override}
)
endif()

if (MSVC)
    add_debug_dep(dep_PNG)
endif ()
