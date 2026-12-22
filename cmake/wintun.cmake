# Wintun support for the Windows backend
# =====================================
# Single source of truth for the pinned wintun distribution, shared by the
# library build and the regress tests.
#
# wintun.dll is NOT a link-time dependency: the library loads it at runtime
# with LoadLibrary. We only need its headers to build, and the DLL itself to
# distribute beside the application / tests.
#
# tuntap_setup_wintun() populates, in the caller's scope:
#   WINTUN_DIR  - root of the distribution (contains include/ and bin/)
#   WINTUN_ARCH - bin subdirectory for the target (amd64/arm/arm64/x86)
#   WINTUN_DLL  - full path to the target's wintun.dll
#
# The distribution is fetched once, pinned by SHA256. If WINTUN_DIR is
# already set (inherited from a parent project, or a local/offline override)
# it is reused and nothing is downloaded. CMake's standard
# -DFETCHCONTENT_SOURCE_DIR_WINTUN=<path> override also works for offline
# builds.

include_guard(GLOBAL)

set(TUNTAP_WINTUN_VERSION "0.14.1")
set(TUNTAP_WINTUN_URL "https://www.wintun.net/builds/wintun-${TUNTAP_WINTUN_VERSION}.zip")
set(TUNTAP_WINTUN_SHA256 "07c256185d6ee3652e09fa55c0b673e2624b565e02c4b9091c79ca7d2f24ef51")

macro(tuntap_setup_wintun)
    # Target architecture -> bin/<arch>/wintun.dll
    if(NOT DEFINED WINTUN_ARCH)
        if(CMAKE_SYSTEM_PROCESSOR STREQUAL "ARM64")
            set(WINTUN_ARCH "arm64")
        elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "ARM")
            set(WINTUN_ARCH "arm")
        elseif(CMAKE_SYSTEM_PROCESSOR STREQUAL "x86")
            set(WINTUN_ARCH "x86")
        else()
            set(WINTUN_ARCH "amd64")
        endif()
    endif()

    # Fetch the pinned distribution unless a directory was already provided.
    if(NOT DEFINED WINTUN_DIR)
        include(FetchContent)
        FetchContent_Declare(wintun
            URL ${TUNTAP_WINTUN_URL}
            URL_HASH SHA256=${TUNTAP_WINTUN_SHA256}
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        FetchContent_MakeAvailable(wintun)
        if(EXISTS ${wintun_SOURCE_DIR}/include/wintun.h)
            set(WINTUN_DIR ${wintun_SOURCE_DIR})
        else()
            set(WINTUN_DIR ${wintun_SOURCE_DIR}/wintun)
        endif()
    endif()

    set(WINTUN_DLL "${WINTUN_DIR}/bin/${WINTUN_ARCH}/wintun.dll")
endmacro()
