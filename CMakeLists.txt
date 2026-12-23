# libtuntap CMakeLists.txt
# ========================
cmake_minimum_required(VERSION 3.23..4.0)

project(libtuntap VERSION 2.2)

include(CTest)
include(CMakePackageConfigHelpers)
include(GenerateExportHeader)

# CMake global options
# --------------------
option(ENABLE_CXX "Enable the C++ wrapper library" ON)

# Tuntap library declaration and portable source files
# --------------------------
add_library(tuntap)
add_library(tuntap::tuntap ALIAS tuntap)

target_sources(tuntap
    PRIVATE tuntap.c private.h tuntap_log.c
    PUBLIC FILE_SET HEADERS FILES tuntap.h)

set_target_properties(tuntap PROPERTIES
    VERSION ${CMAKE_PROJECT_VERSION}
    POSITION_INDEPENDENT_CODE TRUE
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

target_compile_definitions(tuntap PUBLIC ${CMAKE_SYSTEM_NAME})
generate_export_header(tuntap EXPORT_FILE_NAME tuntap-export.h)
target_sources(tuntap PUBLIC 
    FILE_SET generated_headers
    TYPE HEADERS
    BASE_DIRS ${CMAKE_CURRENT_BINARY_DIR}
    FILES ${CMAKE_CURRENT_BINARY_DIR}/tuntap-export.h)

# OS families specific things
# ---------------------------
if(UNIX)
    # Unix specific definitions
    # -------------------------
    target_compile_definitions(tuntap PUBLIC Unix)

    # Unix specific source files
    # --------------------------
    target_sources(tuntap PRIVATE tuntap-unix.c)
endif(UNIX)

if(WIN32)
    # Windows specific definitions
    # ----------------------------
    target_compile_definitions(tuntap PUBLIC Windows)

    # Windows specific source files
    # -----------------------------
    # tuntap-windows.c is the dispatch layer; the two backends implement
    # TUN (wintun) and TAP (legacy OpenVPN) respectively. tuntap-windows.h
    # is the private backend interface and is not installed.
    target_sources(tuntap PRIVATE
        tuntap-windows.c tuntap-windows.h
        tuntap-windows-wintun.c
        tuntap-windows-tap.c)

    # Wintun support (https://www.wintun.net)
    # ----------------------------------------
    # wintun.dll is not a link-time dependency: the wintun backend loads it
    # at runtime with LoadLibrary. The dll must be distributed alongside the
    # final application, see the install rules. The pinned distribution is
    # fetched by the shared module (single source of truth for the version).
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/wintun.cmake)
    tuntap_setup_wintun()
    target_include_directories(tuntap PRIVATE ${WINTUN_DIR}/include)

    # Windows specific dependencies
    # -----------------------------
    target_link_libraries(tuntap PUBLIC ws2_32)
    target_link_libraries(tuntap PRIVATE iphlpapi)
endif(WIN32)

# OS specific things
# ------------------
if(UNIX)
    if(${CMAKE_SYSTEM_NAME} STREQUAL "Linux")
        target_compile_definitions(tuntap PUBLIC _GNU_SOURCE)
        target_sources(tuntap PRIVATE tuntap-unix-linux.c)
    elseif(${CMAKE_SYSTEM_NAME} STREQUAL "OpenBSD")
        target_sources(tuntap PRIVATE tuntap-unix-openbsd.c)
        target_sources(tuntap PRIVATE tuntap-unix-bsd.c)
    elseif(${CMAKE_SYSTEM_NAME} STREQUAL "NetBSD")
        target_sources(tuntap PRIVATE tuntap-unix-netbsd.c)
        target_sources(tuntap PRIVATE tuntap-unix-bsd.c)
    elseif(${CMAKE_SYSTEM_NAME} STREQUAL "FreeBSD")
        target_sources(tuntap PRIVATE tuntap-unix-freebsd.c)
    elseif(${CMAKE_SYSTEM_NAME} STREQUAL "DragonFly")
        target_sources(tuntap PRIVATE tuntap-unix-freebsd.c)
    elseif(${CMAKE_SYSTEM_NAME} STREQUAL "Darwin")
        target_sources(tuntap PRIVATE tuntap-unix-darwin.c)
        target_sources(tuntap PRIVATE tuntap-unix-bsd.c)
    else()
        message(FATAL_ERROR "Your operating system is not supported yet")
    endif()
endif(UNIX)

# C++ Binding definition
# ----------------------
if(ENABLE_CXX)
    add_subdirectory(bindings/cpp)
endif(ENABLE_CXX)

# Install rules
# -------------

configure_package_config_file(tuntap-config.cmake.in tuntap-config.cmake
    INSTALL_DESTINATION lib/cmake/tuntap)

write_basic_package_version_file(tuntap-config-version.cmake
    VERSION ${CMAKE_PROJECT_VERSION}
    COMPATIBILITY AnyNewerVersion)

install(TARGETS tuntap
    EXPORT tuntap-targets
    FILE_SET HEADERS DESTINATION include
    FILE_SET generated_headers DESTINATION include)

install(EXPORT tuntap-targets
    DESTINATION lib/cmake/tuntap
    NAMESPACE tuntap::)

install(FILES
      "${CMAKE_CURRENT_BINARY_DIR}/tuntap-config.cmake"
      "${CMAKE_CURRENT_BINARY_DIR}/tuntap-config-version.cmake"
    DESTINATION lib/cmake/tuntap
)

# Wintun dll, loaded at runtime by the wintun backend
if(WIN32)
    install(PROGRAMS ${WINTUN_DLL}
        DESTINATION bin)
endif()

# Tests rules
# -----------
if (BUILD_TESTING)
    add_subdirectory(regress)
endif ()
