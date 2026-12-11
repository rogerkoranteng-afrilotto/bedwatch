# QNX 8.0, aarch64le: Raspberry Pi 5 quick-start image.
#   cmake -B build-qnx-aarch64le -DCMAKE_TOOLCHAIN_FILE=cmake/nto-aarch64le-qcc.cmake  (q++: callmux, nursecall, board)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(BW_QNX_VARIANT aarch64le)
set(BW_QNX_TOOLARCH aarch64)
set(BW_QNX_DIR aarch64le)
include(${CMAKE_CURRENT_LIST_DIR}/nto-qcc-common.cmake)
