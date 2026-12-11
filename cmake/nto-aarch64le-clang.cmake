# QNX 8.0, aarch64le (Raspberry Pi 5), clang route (bw-eye: OpenCV C++ API).
#   cmake -B build-qnx-aarch64le-eye -DCMAKE_TOOLCHAIN_FILE=cmake/nto-aarch64le-clang.cmake
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(BW_QNX_VARIANT aarch64le)
set(BW_QNX_TOOLARCH aarch64)
set(BW_QNX_DIR aarch64le)
set(BW_CLANG_TRIPLE aarch64-unknown-nto)
set(BW_CLANG_ARCHFLAGS "-march=armv8-a")
include(${CMAKE_CURRENT_LIST_DIR}/nto-clang-common.cmake)
