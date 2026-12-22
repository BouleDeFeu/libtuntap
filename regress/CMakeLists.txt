# libtuntap regression tests CMakeLists.txt
# =========================================
#
cmake_minimum_required(VERSION 3.10...4.0)
project(libtuntap-tests)

if (PROJECT_IS_TOP_LEVEL)
  find_package(tuntap REQUIRED)
  include(CTest)
endif()

# Wintun support on Windows
# -------------------------
# Shared module: single source of truth for the pinned wintun version. When
# built as part of libtuntap, WINTUN_DIR is inherited from the parent and
# nothing is re-downloaded; a standalone build against an installed tuntap
# fetches it here. Sets WINTUN_DIR / WINTUN_ARCH / WINTUN_DLL.
if(WIN32)
  include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/wintun.cmake)
  tuntap_setup_wintun()
endif()

# C based tests
# -------------
file(GLOB ALL_C_TESTS *.c)
list(FILTER ALL_C_TESTS EXCLUDE REGEX "_helper\\.c$")
foreach(SOURCE_FILE ${ALL_C_TESTS})
  get_filename_component(TEST_NAME ${SOURCE_FILE} NAME_WE)

  add_executable(${TEST_NAME} ${SOURCE_FILE})
  target_link_libraries(${TEST_NAME} tuntap::tuntap)
  add_test(NAME tuntap.${TEST_NAME}
           COMMAND $<TARGET_FILE:${TEST_NAME}>)

  if(WIN32 AND EXISTS "${WINTUN_DLL}")
    add_custom_command(TARGET ${TEST_NAME} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${WINTUN_DLL}" "$<TARGET_FILE_DIR:${TEST_NAME}>")
  endif()
endforeach(SOURCE_FILE)

# Integration tests: push real traffic through the device
# --------------------------------------------------------
if(TARGET tun_icmp_echo)
  if(WIN32)
    target_link_libraries(tun_icmp_echo iphlpapi)
  else()
    find_package(Threads REQUIRED)
    target_link_libraries(tun_icmp_echo Threads::Threads)
  endif()
  set_tests_properties(tuntap.tun_icmp_echo PROPERTIES TIMEOUT 60)
endif()

# Shell based tests (needs a posix shell)
# -----------------
if (UNIX)
  file(GLOB ALL_SH_TESTS *.sh)
  foreach(SOURCE_FILE ${ALL_SH_TESTS})
    get_filename_component(TEST_NAME ${SOURCE_FILE} NAME_WE)
    get_filename_component(TEST_SRC_PATH ${SOURCE_FILE} DIRECTORY)

    set(HELPER_NAME "${TEST_NAME}_helper")

    if (EXISTS ${TEST_SRC_PATH}/${HELPER_NAME}.c)
        add_executable(${HELPER_NAME} ${TEST_SRC_PATH}/${HELPER_NAME}.c)
        target_link_libraries(${HELPER_NAME} tuntap::tuntap)
    endif()
    add_test(NAME tuntap.${TEST_NAME}
            COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/${TEST_NAME}.sh)
  endforeach(SOURCE_FILE)
endif()

# "Will fail" tests
# -----------------

if(${CMAKE_SYSTEM_NAME} STREQUAL "Darwin" OR ${CMAKE_SYSTEM_NAME} STREQUAL "Windows")
  set_tests_properties(tuntap.tap_set_debug PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tun_set_debug PROPERTIES WILL_FAIL true)
endif()

# There is no debug mode for tap on NetBSD
if(${CMAKE_SYSTEM_NAME} STREQUAL "NetBSD")
  set_tests_properties(tuntap.tap_set_debug PROPERTIES WILL_FAIL true)
endif()

# Debug mode is a disabled compile time option on OpenBSD
if(${CMAKE_SYSTEM_NAME} STREQUAL "OpenBSD")
  set_tests_properties(tuntap.tap_set_debug PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tun_set_debug PROPERTIES WILL_FAIL true)
endif()

# Persistence is not implemented on Darwin
if(${CMAKE_SYSTEM_NAME} STREQUAL "Darwin")
  set_tests_properties(tuntap.tap_persist_destroy PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tun_persist_destroy PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tap_persist_release PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tun_persist_release PROPERTIES WILL_FAIL true)
endif()

# Only Linux, FreeBSD and DragonFly have a tuntap_set_ifname() implemented
if((NOT ${CMAKE_SYSTEM_NAME} STREQUAL "Linux") AND (NOT ${CMAKE_SYSTEM_NAME} STREQUAL "FreeBSD") AND (NOT ${CMAKE_SYSTEM_NAME} STREQUAL "DragonFly"))
  set_tests_properties(tuntap.tap_set_ifname PROPERTIES WILL_FAIL true)
endif()

# Only Linux has a tuntap_sys_set_ipv6() implemented
if(NOT ${CMAKE_SYSTEM_NAME} STREQUAL "Linux")
  set_tests_properties(tuntap.tap_up_set_ipv6 PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tun_up_set_ipv6 PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tap_set_ipv6_up PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tun_set_ipv6_up PROPERTIES WILL_FAIL true)
endif()

# Only FreeBSD and OpenBSD have a tuntap_set_descr() implemented
if((NOT ${CMAKE_SYSTEM_NAME} STREQUAL "FreeBSD") AND (NOT ${CMAKE_SYSTEM_NAME} STREQUAL "OpenBSD"))
  set_tests_properties(tuntap.tap_set_descr PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tap_set_get_descr PROPERTIES WILL_FAIL true)
endif()

# The tun_icmp_echo integration test is verified on Linux and Windows. The
# BSDs do not pass it in the CI environment yet (raw ICMP / tun routing).
if(${CMAKE_SYSTEM_NAME} STREQUAL "FreeBSD" OR ${CMAKE_SYSTEM_NAME} STREQUAL "NetBSD" OR ${CMAKE_SYSTEM_NAME} STREQUAL "OpenBSD")
  set_tests_properties(tuntap.tun_icmp_echo PROPERTIES WILL_FAIL true)
endif()

# Windows work-in-progress (tap)
if(${CMAKE_SYSTEM_NAME} STREQUAL "Windows")
  set_tests_properties(tuntap.tap_set_get_mtu PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tap_set_get_hwaddr PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tap_set_hwaddr_random PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tap_set_debug PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tap_set_ifname PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tap_set_descr PROPERTIES WILL_FAIL true)
endif()

# Windows work-in-progress (tun, implemented with wintun)
# Note: the tun tests require administrator privileges and wintun.dll.
if(${CMAKE_SYSTEM_NAME} STREQUAL "Windows")
  set_tests_properties(tuntap.tun_set_debug PROPERTIES WILL_FAIL true)
endif()

# Wintun device tests self-skip with exit code 77 when not elevated
# (see test_admin.h); report that as Skipped instead of Failed.
if(${CMAKE_SYSTEM_NAME} STREQUAL "Windows")
  set(TUNTAP_ADMIN_TESTS
    tun_icmp_echo
    tun_set_get_mtu
    tun_set_hwaddr
    tun_set_hwaddr_random
    tun_set_ip_invalid_addr
    tun_set_ip_negative_netmask
    tun_set_ip_null
    tun_set_ipv4_up
    tun_set_ipv6_up
    tun_start_any
    tun_start_unit0
    tun_up
    tun_up_set_ipv4
    tun_up_set_ipv6)
  foreach(T ${TUNTAP_ADMIN_TESTS})
    set_tests_properties(tuntap.${T} PROPERTIES SKIP_RETURN_CODE 77)
  endforeach()
  # wintun implements set_mtu and IPv6, and the set_hwaddr tests encode the
  # expected failure in the test binary itself: undo the generic WILL_FAIL
  # marks from the non-Linux block above.
  set_tests_properties(tuntap.tun_set_ipv6_up tuntap.tun_up_set_ipv6
    PROPERTIES WILL_FAIL FALSE)
endif()

# FreeBSD work-in-progress
if(${CMAKE_SYSTEM_NAME} STREQUAL "FreeBSD")
  set_tests_properties(tuntap.tap_up_set_ipv4 PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tun_up_set_ipv4 PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tap_set_ipv4_up PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tun_set_ipv4_up PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tap_persist_destroy PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tun_persist_destroy PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tap_persist_release PROPERTIES WILL_FAIL true)
  set_tests_properties(tuntap.tun_persist_release PROPERTIES WILL_FAIL true)
endif()
