#
# SPDX-License-Identifier: MIT
#
# libsmb2 (LGPL-2.1). Always linked dynamically: the device gets it from
# Debian's libsmb2-6 package, declared in the .deb's Depends.
#
# Provides the interface target `netshares_smb2`.
#
# Desktop: the system's libsmb2-dev via pkg-config.
# Device (cross) builds: the BSP sysroot if it has libsmb2; otherwise the
# official Debian 13 arm64 packages, downloaded once into .cache/ and checked
# against the SHA-256 published in Debian's trixie/main Packages index.

set(NETSHARES_LIBSMB2_DEBIAN_VERSION "6.2+dfsg-2+deb13u1")

add_library(netshares_smb2 INTERFACE)

if(USE_DESKTOP)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBSMB2 REQUIRED IMPORTED_TARGET libsmb2)
    target_link_libraries(netshares_smb2 INTERFACE PkgConfig::LIBSMB2)
    message(STATUS "libsmb2: system ${LIBSMB2_VERSION}")
    return()
endif()

cm0_find_header(SMB2_INCLUDE_DIR smb2/libsmb2.h ${CM0_INCLUDE_HINTS})
cm0_find_library(SMB2_LIBRARY smb2)

if(NOT SMB2_INCLUDE_DIR OR NOT SMB2_LIBRARY)
    if(NOT CM0_ALLOW_FETCH_DEPS)
        message(FATAL_ERROR
            "libsmb2 not found in the BSP sysroot and CM0_ALLOW_FETCH_DEPS=OFF.\n"
            "Install libsmb2-dev:arm64 into the sysroot, or reconfigure with -DCM0_ALLOW_FETCH_DEPS=ON.")
    endif()

    set(_smb2_root "${CMAKE_SOURCE_DIR}/.cache/libsmb2-arm64-${NETSHARES_LIBSMB2_DEBIAN_VERSION}")
    set(_smb2_pool "https://deb.debian.org/debian/pool/main/libs/libsmb2")
    set(_smb2_packages libsmb2-6 libsmb2-dev)
    set(_smb2_sha256
        1cdfcf1a5db6f942389a6f68c23e2f75f16c8d8c7b4918fd882bffde5efbdae2
        74ccec31d5189cab912a6a4bf11233a7b8ad9b690a2a741cc0f268e86fe3ab0c)

    if(NOT EXISTS "${_smb2_root}/usr/include/smb2/libsmb2.h")
        foreach(_pkg _sha IN ZIP_LISTS _smb2_packages _smb2_sha256)
            set(_deb "${_smb2_root}/${_pkg}.deb")
            set(_url "${_smb2_pool}/${_pkg}_${NETSHARES_LIBSMB2_DEBIAN_VERSION}_arm64.deb")
            message(STATUS "libsmb2: downloading ${_url}")
            file(DOWNLOAD "${_url}" "${_deb}" EXPECTED_HASH SHA256=${_sha} TLS_VERIFY ON STATUS _status)
            list(GET _status 0 _code)
            if(NOT _code EQUAL 0)
                message(FATAL_ERROR "libsmb2: download failed: ${_status}")
            endif()
            # A .deb is an ar archive holding data.tar.*.
            set(_unpack "${_smb2_root}/${_pkg}")
            file(ARCHIVE_EXTRACT INPUT "${_deb}" DESTINATION "${_unpack}")
            file(GLOB _data "${_unpack}/data.tar.*")
            file(ARCHIVE_EXTRACT INPUT "${_data}" DESTINATION "${_smb2_root}")
        endforeach()
    endif()

    set(SMB2_INCLUDE_DIR "${_smb2_root}/usr/include")
    set(SMB2_LIBRARY "${_smb2_root}/usr/lib/${CM0_MULTIARCH}/libsmb2.so")
    if(NOT EXISTS "${SMB2_INCLUDE_DIR}/smb2/libsmb2.h" OR NOT EXISTS "${SMB2_LIBRARY}")
        message(FATAL_ERROR "libsmb2: unpacked packages are missing the header or library in ${_smb2_root}")
    endif()
endif()

target_include_directories(netshares_smb2 INTERFACE "${SMB2_INCLUDE_DIR}")
target_link_libraries(netshares_smb2 INTERFACE "${SMB2_LIBRARY}")
message(STATUS "libsmb2: ${SMB2_LIBRARY}")
