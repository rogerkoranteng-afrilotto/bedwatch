# Shared part of the q++ QNX 8.0 toolchain files (nto-x86_64-qcc.cmake, nto-aarch64le-qcc.cmake).
# Builds the processes that do not use the OpenCV C++ API: bw-callmux,
# bw-nursecall, bw-board (SDL2) and bw-eval. The eye uses the clang toolchain
# (qnx-<arch>-clang.cmake) instead; see BUILDING.md "Two compilers".
# Needs the SDP environment:  source ~/qnx800/qnxsdp-env.sh
# and an apk sysroot (SDL2 etc.): -DQNX_SYSROOT=<dir>, $QNX_SYSROOT, or ~/qnx-sysroot-<arch>.
set(CMAKE_SYSTEM_NAME QNX)
set(CMAKE_SYSTEM_VERSION 8.0)
if(NOT DEFINED ENV{QNX_HOST} OR NOT DEFINED ENV{QNX_TARGET})
  message(FATAL_ERROR "source ~/qnx800/qnxsdp-env.sh first")
endif()
set(QNX_HOST $ENV{QNX_HOST})
set(QNX_TARGET $ENV{QNX_TARGET})
set(CMAKE_C_COMPILER ${QNX_HOST}/usr/bin/qcc)
set(CMAKE_CXX_COMPILER ${QNX_HOST}/usr/bin/q++)
set(CMAKE_C_COMPILER_TARGET gcc_nto${BW_QNX_VARIANT})
set(CMAKE_CXX_COMPILER_TARGET gcc_nto${BW_QNX_VARIANT}_cxx)
set(CMAKE_AR ${QNX_HOST}/usr/bin/nto${BW_QNX_TOOLARCH}-ar CACHE PATH "")
set(CMAKE_RANLIB ${QNX_HOST}/usr/bin/nto${BW_QNX_TOOLARCH}-ranlib CACHE PATH "")
# apk sysroot: -DQNX_SYSROOT=<dir>, else $QNX_SYSROOT, else ~/qnx-sysroot-<arch>.
# Built by tools/apkroot/bw_apkroot.py (BUILDING.md section 2).
if(DEFINED ENV{QNX_SYSROOT})
  set(_bw_sysroot "$ENV{QNX_SYSROOT}")
else()
  set(_bw_sysroot "$ENV{HOME}/qnx-sysroot-${BW_QNX_DIR}")
endif()
set(QNX_SYSROOT "${_bw_sysroot}" CACHE PATH "apk sysroot (sdl2-compat-dev, onnxruntime-dev, opencv-dev, qnx-sf-camapi)")
if(NOT EXISTS "${QNX_SYSROOT}/PACKAGES.txt")
  message(FATAL_ERROR "No apk sysroot at ${QNX_SYSROOT}. Run: python3 -I tools/apkroot/bw_apkroot.py --arch ${BW_QNX_DIR} --into ${QNX_SYSROOT}")
endif()
set(CMAKE_FIND_ROOT_PATH ${QNX_TARGET} ${QNX_TARGET}/${BW_QNX_DIR} ${QNX_SYSROOT})
list(APPEND CMAKE_PREFIX_PATH /usr)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
# The SDP's own lib dir goes before the sysroot's: the sysroot's libc++.so is
# LLVM's ABI v1 and must never replace q++'s libc++ (ABI v2).
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "-L${QNX_TARGET}/${BW_QNX_DIR}/usr/lib -L${QNX_TARGET}/${BW_QNX_DIR}/lib -Wl,-rpath-link,${QNX_SYSROOT}/usr/lib")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES BW_QNX_VARIANT BW_QNX_TOOLARCH BW_QNX_DIR QNX_SYSROOT)
