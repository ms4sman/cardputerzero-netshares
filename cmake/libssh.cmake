#
# SPDX-License-Identifier: MIT
#
# libssh (LGPL-2.1), for SFTP. Always linked dynamically: the device gets it
# from Debian's libssh-4 package, declared in the .deb's Depends.
#
# Provides the interface target `netshares_ssh`.
#
# Desktop: the system's libssh-dev via pkg-config.
# Device (cross) builds: the BSP sysroot if it has libssh; otherwise the
# official Debian 13 arm64 packages, downloaded once into .cache/ and checked
# against the SHA-256 published in Debian's trixie/main Packages index.

set(NETSHARES_LIBSSH_DEBIAN_VERSION "0.11.5-0+deb13u1")

add_library(netshares_ssh INTERFACE)

if(USE_DESKTOP)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBSSH REQUIRED IMPORTED_TARGET libssh>=0.11)
    target_link_libraries(netshares_ssh INTERFACE PkgConfig::LIBSSH)
    message(STATUS "libssh: system ${LIBSSH_VERSION}")
    return()
endif()

cm0_find_header(SSH_INCLUDE_DIR libssh/libssh.h ${CM0_INCLUDE_HINTS})
cm0_find_library(SSH_LIBRARY ssh)

if(NOT SSH_INCLUDE_DIR OR NOT SSH_LIBRARY)
    if(NOT CM0_ALLOW_FETCH_DEPS)
        message(FATAL_ERROR
            "libssh not found in the BSP sysroot and CM0_ALLOW_FETCH_DEPS=OFF.\n"
            "Install libssh-dev:arm64 into the sysroot, or reconfigure with -DCM0_ALLOW_FETCH_DEPS=ON.")
    endif()

    set(_ssh_root "${CMAKE_SOURCE_DIR}/.cache/libssh-arm64-${NETSHARES_LIBSSH_DEBIAN_VERSION}")
    set(_ssh_pool "https://deb.debian.org/debian/pool/main/libs/libssh")
    set(_ssh_packages libssh-4 libssh-dev)
    set(_ssh_sha256
        bc70c157a3850050e256d293be0e5a851b1f98ae6dd4e31b2c7d237b670eb1c9
        dfa8f2256e0a019ee22bd708293e427128524f65aefc14e34c4edd132afc3f4d)

    if(NOT EXISTS "${_ssh_root}/usr/include/libssh/libssh.h")
        foreach(_pkg _sha IN ZIP_LISTS _ssh_packages _ssh_sha256)
            set(_deb "${_ssh_root}/${_pkg}.deb")
            set(_url "${_ssh_pool}/${_pkg}_${NETSHARES_LIBSSH_DEBIAN_VERSION}_arm64.deb")
            message(STATUS "libssh: downloading ${_url}")
            file(DOWNLOAD "${_url}" "${_deb}" EXPECTED_HASH SHA256=${_sha} TLS_VERIFY ON STATUS _status)
            list(GET _status 0 _code)
            if(NOT _code EQUAL 0)
                message(FATAL_ERROR "libssh: download failed: ${_status}")
            endif()
            # A .deb is an ar archive holding data.tar.*.
            set(_unpack "${_ssh_root}/${_pkg}")
            file(ARCHIVE_EXTRACT INPUT "${_deb}" DESTINATION "${_unpack}")
            file(GLOB _data "${_unpack}/data.tar.*")
            file(ARCHIVE_EXTRACT INPUT "${_data}" DESTINATION "${_ssh_root}")
        endforeach()
    endif()

    set(SSH_INCLUDE_DIR "${_ssh_root}/usr/include")
    set(SSH_LIBRARY "${_ssh_root}/usr/lib/${CM0_MULTIARCH}/libssh.so")
    if(NOT EXISTS "${SSH_INCLUDE_DIR}/libssh/libssh.h" OR NOT EXISTS "${SSH_LIBRARY}")
        message(FATAL_ERROR "libssh: unpacked packages are missing the header or library in ${_ssh_root}")
    endif()
endif()

target_include_directories(netshares_ssh INTERFACE "${SSH_INCLUDE_DIR}")
target_link_libraries(netshares_ssh INTERFACE "${SSH_LIBRARY}")
message(STATUS "libssh: ${SSH_LIBRARY}")
