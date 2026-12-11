# QNX 8.0, x86_64, clang route (bw-eye: OpenCV C++ API). See nto-clang-common.cmake.
#   cmake -B build-qnx-x86_64-eye -DCMAKE_TOOLCHAIN_FILE=cmake/nto-x86_64-clang.cmake
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(BW_QNX_VARIANT x86_64)
set(BW_QNX_TOOLARCH x86_64)
set(BW_QNX_DIR x86_64)
set(BW_CLANG_TRIPLE x86_64-pc-nto)
set(BW_CLANG_ARCHFLAGS "-D__X86_64__")
include(${CMAKE_CURRENT_LIST_DIR}/nto-clang-common.cmake)
