#
# SPDX-License-Identifier: MIT
#
# libcurl (curl license, MIT-style), expat (MIT) and OpenSSL's libcrypto
# (Apache-2.0, for certificate fingerprints), for WebDAV. Always linked
# dynamically: the device gets them from Debian's libcurl4t64, libexpat1 and
# libssl3t64 packages, declared in the .deb's Depends.
#
# Provides the interface targets `netshares_curl`, `netshares_expat` and
# `netshares_crypto`.
#
# Desktop: the system's libcurl4-openssl-dev, libexpat1-dev and libssl-dev.
# Device (cross) builds: the BSP sysroot (which has both); otherwise the
# official Debian 13 arm64 packages, downloaded once into .cache/ and checked
# against the SHA-256 published in Debian's trixie/main Packages index.

set(NETSHARES_CURL_DEBIAN_VERSION "8.14.1-2+deb13u7")
set(NETSHARES_EXPAT_DEBIAN_VERSION "2.9.0-1~deb13u1")

add_library(netshares_curl INTERFACE)
add_library(netshares_expat INTERFACE)
add_library(netshares_crypto INTERFACE)

if(USE_DESKTOP)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBCURL REQUIRED IMPORTED_TARGET libcurl>=7.85)
    pkg_check_modules(EXPAT REQUIRED IMPORTED_TARGET expat)
    target_link_libraries(netshares_curl INTERFACE PkgConfig::LIBCURL)
    target_link_libraries(netshares_expat INTERFACE PkgConfig::EXPAT)
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
    target_link_libraries(netshares_crypto INTERFACE OpenSSL::Crypto)
    message(STATUS "libcurl: system ${LIBCURL_VERSION}; expat: system ${EXPAT_VERSION}; OpenSSL ${OPENSSL_VERSION}")
    return()
endif()

# Downloads Debian arm64 packages into `root` and unpacks them there.
function(netshares_fetch_debs root pool)
    cmake_parse_arguments(FETCH "" "" "PACKAGES;SHA256;VERSION" ${ARGN})
    foreach(_pkg _sha IN ZIP_LISTS FETCH_PACKAGES FETCH_SHA256)
        set(_deb "${root}/${_pkg}.deb")
        set(_url "${pool}/${_pkg}_${FETCH_VERSION}_arm64.deb")
        message(STATUS "webdav: downloading ${_url}")
        file(DOWNLOAD "${_url}" "${_deb}" EXPECTED_HASH SHA256=${_sha} TLS_VERIFY ON STATUS _status)
        list(GET _status 0 _code)
        if(NOT _code EQUAL 0)
            message(FATAL_ERROR "webdav: download failed: ${_status}")
        endif()
        # A .deb is an ar archive holding data.tar.*.
        set(_unpack "${root}/${_pkg}")
        file(ARCHIVE_EXTRACT INPUT "${_deb}" DESTINATION "${_unpack}")
        file(GLOB _data "${_unpack}/data.tar.*")
        file(ARCHIVE_EXTRACT INPUT "${_data}" DESTINATION "${root}")
    endforeach()
endfunction()

cm0_find_header(CURL_INCLUDE_DIR curl/curl.h ${CM0_INCLUDE_HINTS})
cm0_find_library(CURL_LIBRARY curl)
if(NOT CURL_INCLUDE_DIR OR NOT CURL_LIBRARY)
    if(NOT CM0_ALLOW_FETCH_DEPS)
        message(FATAL_ERROR
            "libcurl not found in the BSP sysroot and CM0_ALLOW_FETCH_DEPS=OFF.\n"
            "Install libcurl4-openssl-dev:arm64 into the sysroot, or reconfigure with -DCM0_ALLOW_FETCH_DEPS=ON.")
    endif()
    set(_curl_root "${CMAKE_SOURCE_DIR}/.cache/libcurl-arm64-${NETSHARES_CURL_DEBIAN_VERSION}")
    if(NOT EXISTS "${_curl_root}/usr/include/${CM0_MULTIARCH}/curl/curl.h")
        netshares_fetch_debs("${_curl_root}" "https://deb.debian.org/debian/pool/main/c/curl"
            VERSION "${NETSHARES_CURL_DEBIAN_VERSION}"
            PACKAGES libcurl4t64 libcurl4-openssl-dev
            SHA256 264718feb6d2466fff82da4dd783a1f221ae73031fbda7a9e398cc5861fd2303
                   013f0a7c3cda820a77133a7cc36e8b07d1646260c7f8dee8c93b63641b823485)
    endif()
    set(CURL_INCLUDE_DIR "${_curl_root}/usr/include/${CM0_MULTIARCH}")
    set(CURL_LIBRARY "${_curl_root}/usr/lib/${CM0_MULTIARCH}/libcurl.so")
endif()

cm0_find_header(EXPAT_INCLUDE_DIR expat.h ${CM0_INCLUDE_HINTS})
cm0_find_library(EXPAT_LIBRARY expat)
if(NOT EXPAT_INCLUDE_DIR OR NOT EXPAT_LIBRARY)
    if(NOT CM0_ALLOW_FETCH_DEPS)
        message(FATAL_ERROR
            "expat not found in the BSP sysroot and CM0_ALLOW_FETCH_DEPS=OFF.\n"
            "Install libexpat1-dev:arm64 into the sysroot, or reconfigure with -DCM0_ALLOW_FETCH_DEPS=ON.")
    endif()
    set(_expat_root "${CMAKE_SOURCE_DIR}/.cache/expat-arm64-${NETSHARES_EXPAT_DEBIAN_VERSION}")
    if(NOT EXISTS "${_expat_root}/usr/include/expat.h")
        netshares_fetch_debs("${_expat_root}" "https://deb.debian.org/debian/pool/main/e/expat"
            VERSION "${NETSHARES_EXPAT_DEBIAN_VERSION}"
            PACKAGES libexpat1 libexpat1-dev
            SHA256 d9e1c50fcdad079fe16d77f1578adcc763be1bf7f2da7fa8adca7010b0c84c83
                   d8bc76e2628931aff14bebc69fcfdc1597e0f467db56a3cabb98ce544c6dea75)
    endif()
    set(EXPAT_INCLUDE_DIR "${_expat_root}/usr/include")
    set(EXPAT_LIBRARY "${_expat_root}/usr/lib/${CM0_MULTIARCH}/libexpat.so")
endif()

foreach(_check "${CURL_INCLUDE_DIR}/curl/curl.h" "${CURL_LIBRARY}" "${EXPAT_INCLUDE_DIR}/expat.h" "${EXPAT_LIBRARY}")
    if(NOT EXISTS "${_check}")
        message(FATAL_ERROR "webdav: missing ${_check}")
    endif()
endforeach()

# libcrypto: the BSP sysroot has it (libcurl needs it anyway).
cm0_find_header(CRYPTO_INCLUDE_DIR openssl/x509.h ${CM0_INCLUDE_HINTS})
cm0_find_library(CRYPTO_LIBRARY crypto)
if(NOT CRYPTO_INCLUDE_DIR OR NOT CRYPTO_LIBRARY)
    message(FATAL_ERROR "OpenSSL's libcrypto not found in the BSP sysroot: install libssl-dev:arm64 into it.")
endif()
target_include_directories(netshares_crypto INTERFACE "${CRYPTO_INCLUDE_DIR}")
target_link_libraries(netshares_crypto INTERFACE "${CRYPTO_LIBRARY}")

target_include_directories(netshares_curl INTERFACE "${CURL_INCLUDE_DIR}")
target_link_libraries(netshares_curl INTERFACE "${CURL_LIBRARY}")
target_include_directories(netshares_expat INTERFACE "${EXPAT_INCLUDE_DIR}")
target_link_libraries(netshares_expat INTERFACE "${EXPAT_LIBRARY}")
message(STATUS "libcurl: ${CURL_LIBRARY}; expat: ${EXPAT_LIBRARY}")
