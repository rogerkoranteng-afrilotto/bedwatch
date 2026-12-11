# QNX 8.0, x86_64: the QEMU quick-start / CTI image.
#   cmake -B build-qnx-x86_64 -DCMAKE_TOOLCHAIN_FILE=cmake/nto-x86_64-qcc.cmake      (q++: callmux, nursecall, board)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(BW_QNX_VARIANT x86_64)
set(BW_QNX_TOOLARCH x86_64)
set(BW_QNX_DIR x86_64)
include(${CMAKE_CURRENT_LIST_DIR}/nto-qcc-common.cmake)
