# Shared part of the clang QNX 8.0 toolchain files (nto-x86_64-clang.cmake,
# nto-aarch64le-clang.cmake). Builds bw-eye, the one process that uses the
# OpenCV C++ API.
#
# Why clang: the QNX apk OpenCV and ONNX Runtime are built against LLVM libc++
# (ABI v1, std::__1); the SDP's q++ is GCC 12 with libc++ ABI v2 (std::__2) and
# cannot parse the libc++ 22 headers. So the host clang++ compiles C++ as a
# generic ELF compiler with qcc's predefined macros and the apk's libc++
# headers, and qcc links (QNX crt files, ldqnx, libc) against the apk libc++.
# Nothing compiled here is ever linked with q++ objects: this build tree holds
# its own copies of bw_core/bw_platform.
#   source ~/qnx800/qnxsdp-env.sh   (QNX_HOST, QNX_TARGET)
set(CMAKE_SYSTEM_NAME QNX)
set(CMAKE_SYSTEM_VERSION 8.0)
if(NOT DEFINED ENV{QNX_HOST} OR NOT DEFINED ENV{QNX_TARGET})
  message(FATAL_ERROR "source ~/qnx800/qnxsdp-env.sh first")
endif()
set(QNX_HOST $ENV{QNX_HOST})
set(QNX_TARGET $ENV{QNX_TARGET})
if(NOT BW_CLANGXX)
  find_program(BW_CLANGXX NAMES clang++-21 clang++-22 clang++-20 clang++ REQUIRED)
endif()
execute_process(COMMAND "${BW_CLANGXX}" -print-resource-dir
                OUTPUT_VARIABLE _bw_clang_res OUTPUT_STRIP_TRAILING_WHITESPACE)
# apk sysroot: -DQNX_SYSROOT=<dir>, else $QNX_SYSROOT, else ~/qnx-sysroot-<arch>.
# Built by tools/apkroot/bw_apkroot.py (BUILDING.md section 2).
if(DEFINED ENV{QNX_SYSROOT})
  set(_bw_sysroot "$ENV{QNX_SYSROOT}")
else()
  set(_bw_sysroot "$ENV{HOME}/qnx-sysroot-${BW_QNX_DIR}")
endif()
set(QNX_SYSROOT "${_bw_sysroot}" CACHE PATH "apk sysroot (opencv-dev, onnxruntime-dev, qnx-sf-camapi, libc++-dev)")
if(NOT EXISTS "${QNX_SYSROOT}/PACKAGES.txt")
  message(FATAL_ERROR "No apk sysroot at ${QNX_SYSROOT}. Run: python3 -I tools/apkroot/bw_apkroot.py --arch ${BW_QNX_DIR} --into ${QNX_SYSROOT}")
endif()
if(NOT EXISTS "${QNX_SYSROOT}/usr/include/c++/v1")
  message(FATAL_ERROR "${QNX_SYSROOT} has no libc++ headers (apk libc++-dev)")
endif()

set(CMAKE_C_COMPILER ${QNX_HOST}/usr/bin/qcc)
set(CMAKE_C_COMPILER_TARGET gcc_nto${BW_QNX_VARIANT})
set(CMAKE_CXX_COMPILER "${BW_CLANGXX}")
set(CMAKE_CXX_COMPILER_TARGET ${BW_CLANG_TRIPLE})
set(CMAKE_AR ${QNX_HOST}/usr/bin/nto${BW_QNX_TOOLARCH}-ar CACHE PATH "")
set(CMAKE_RANLIB ${QNX_HOST}/usr/bin/nto${BW_QNX_TOOLARCH}-ranlib CACHE PATH "")

set(CMAKE_CXX_FLAGS_INIT "-fPIE -fstack-protector-strong -nostdinc -nostdinc++ \
-D__QNX__=800 -D__QNXNTO__ -D__unix__ -D__unix -D__ELF__ -D__LITTLEENDIAN__ -D_QNX_SOURCE ${BW_CLANG_ARCHFLAGS} \
-isystem ${QNX_SYSROOT}/usr/include/c++/v1 -isystem ${QNX_SYSROOT}/usr/include/shims \
-isystem ${_bw_clang_res}/include -isystem ${QNX_TARGET}/usr/include")

set(CMAKE_FIND_ROOT_PATH ${QNX_TARGET} ${QNX_TARGET}/${BW_QNX_DIR} ${QNX_SYSROOT})
list(APPEND CMAKE_PREFIX_PATH /usr)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# qcc links: crt files, ldqnx-64.so.2, libc; then the apk libc++ (ABI v1).
# -z noexecstack: the SDP crtn.o has no .note.GNU-stack, and ld would otherwise
# mark the clang-built binary as needing an executable stack (GNU_STACK RWE).
set(_bw_qcc "${QNX_HOST}/usr/bin/qcc -Vgcc_nto${BW_QNX_VARIANT}")
set(_bw_cxxrt "-Wl,-z,noexecstack -L${QNX_SYSROOT}/usr/lib -Wl,-rpath-link,${QNX_SYSROOT}/usr/lib -lc++ -lc++abi -llocale -lm")
set(CMAKE_CXX_LINK_EXECUTABLE
    "${_bw_qcc} <FLAGS> <CMAKE_CXX_LINK_FLAGS> <LINK_FLAGS> <OBJECTS> -o <TARGET> <LINK_LIBRARIES> ${_bw_cxxrt}")
set(CMAKE_CXX_COMPILER_WORKS TRUE)   # the check would link a QNX binary with clang's own driver
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES BW_CLANGXX BW_QNX_VARIANT BW_QNX_TOOLARCH BW_QNX_DIR
     BW_CLANG_TRIPLE BW_CLANG_ARCHFLAGS QNX_SYSROOT)
