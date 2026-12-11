cmake_minimum_required(VERSION 3.16)
project(bedwatch VERSION 0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
add_compile_options(-Wall -Wextra)

option(BW_BUILD_VISION "Build the eye (needs OpenCV + ONNX Runtime)" ON)
option(BW_BUILD_BOARD "Build the SDL2 nurse-station board" ON)
option(BW_BUILD_TESTS "Build unit tests" ON)

# On QNX one tree is built per compiler and never mixed (BUILDING.md "Two compilers"):
#   q++   (cmake/qnx-<arch>.cmake)       -> bw-callmux, bw-nursecall, bw-board, bw-eval
#   clang (cmake/qnx-<arch>-clang.cmake) -> bw-eye (OpenCV C++ API, apk libc++ ABI v1)
if(CMAKE_SYSTEM_NAME STREQUAL "QNX")
  set(BW_QNX ON)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(BW_QNX_ROLE eye)
  else()
    set(BW_QNX_ROLE control)
    set(BW_BUILD_VISION OFF)
  endif()
  set(BW_BUILD_TESTS OFF)
  message(STATUS "bedwatch: building the QNX ${BW_QNX_ROLE} processes for ${CMAKE_SYSTEM_PROCESSOR}")
else()
  set(BW_QNX OFF)
  set(BW_QNX_ROLE host)
endif()
# The eye on QNX reads frames through camapi only; file input pulls in OpenCV
# videoio and with it ffmpeg + gstreamer (about 80 MB on the target).
if(BW_QNX)
  option(BW_EYE_FILE_INPUT "bw-eye can also read video files (OpenCV videoio)" OFF)
else()
  set(BW_EYE_FILE_INPUT ON)
endif()

# ---- portable core: no OS, no pixels -----------------------------------------
add_library(bw_core STATIC
  src/core/protocol.cpp
  src/core/posture.cpp
  src/core/callmux.cpp
  src/core/relay_bank.cpp
  src/core/relay_driver.cpp
  src/core/relay_pump.cpp
  src/core/config.cpp
  src/core/clock.cpp
)
target_include_directories(bw_core PUBLIC src/core)
find_package(Threads REQUIRED)
target_link_libraries(bw_core PUBLIC Threads::Threads)

# ---- platform layer: QNX native IPC or the host adapter ----------------------
if(BW_QNX)
  add_library(bw_platform STATIC src/qnx/trace.cpp src/qnx/eye_link_qnx.cpp src/qnx/rt.cpp)
  target_include_directories(bw_platform PUBLIC src/qnx)
  target_link_libraries(bw_platform PUBLIC bw_core slog2 tracelog)
else()
  add_library(bw_platform STATIC src/host/trace_host.cpp src/host/eye_link_host.cpp src/host/sched_host.cpp)
  target_include_directories(bw_platform PUBLIC src/host)
  target_link_libraries(bw_platform PUBLIC bw_core)
endif()

# ---- vision: pose model + view check (OpenCV imgproc + ONNX Runtime) ---------
if(BW_BUILD_VISION)
  if(BW_EYE_FILE_INPUT)
    find_package(OpenCV QUIET COMPONENTS core imgproc videoio)
  else()
    find_package(OpenCV QUIET COMPONENTS core imgproc)
  endif()
  set(ORT_ROOT "${CMAKE_SOURCE_DIR}/third_party/onnxruntime-linux-x64-1.24.4" CACHE PATH "ONNX Runtime root")
  find_path(ORT_INCLUDE onnxruntime_cxx_api.h
    HINTS ${ORT_ROOT}/include ${QNX_SYSROOT}/usr/include/onnxruntime ${QNX_SYSROOT}/usr/include)
  find_library(ORT_LIB onnxruntime HINTS ${ORT_ROOT}/lib ${QNX_SYSROOT}/usr/lib)
  if(OpenCV_FOUND AND ORT_INCLUDE AND ORT_LIB)
    add_library(bw_vision STATIC src/vision/pose_engine.cpp src/vision/view_check.cpp src/vision/eye_pipeline.cpp)
    target_include_directories(bw_vision PUBLIC src/vision ${ORT_INCLUDE} ${OpenCV_INCLUDE_DIRS})
    target_link_libraries(bw_vision PUBLIC bw_core ${OpenCV_LIBS} ${ORT_LIB})
    set(BW_HAVE_VISION ON)

    # Offline: video -> keypoint track (no pixels written). Used by the evaluation.
    # On QNX it reads the file cameras' raw .mov clips only (tools/rawmov.hpp), so the
    # target needs no OpenCV videoio; on the host it also reads the dataset's .mp4.
    add_executable(bw-track tools/track_main.cpp)
    target_include_directories(bw-track PRIVATE tools)
    target_link_libraries(bw-track PRIVATE bw_vision)
    if(BW_EYE_FILE_INPUT)
      target_compile_definitions(bw-track PRIVATE BW_TRACK_VIDEOIO)
    endif()
  else()
    message(WARNING "OpenCV or ONNX Runtime not found: eye and tracker not built")
  endif()
endif()

# Decision-layer evaluation over saved keypoint tracks (no model needed).
if(NOT BW_QNX_ROLE STREQUAL "eye")
  add_executable(bw-eval tools/eval_main.cpp)
  target_link_libraries(bw-eval PRIVATE bw_core)
endif()

# ---- the ward processes -------------------------------------------------------
if(BW_QNX_ROLE STREQUAL "eye")
  # control processes come from the q++ tree
elseif(BW_QNX)
  add_executable(bw-callmux src/qnx/callmux_qnx.cpp)
  target_link_libraries(bw-callmux PRIVATE bw_platform)
  add_executable(bw-nursecall src/qnx/nursecall_resmgr.cpp)
  target_link_libraries(bw-nursecall PRIVATE bw_platform)
  add_executable(bw-contacts src/qnx/contacts_stub.cpp)
  target_link_libraries(bw-contacts PRIVATE bw_platform)
else()
  add_executable(bw-callmux src/host/callmux_host.cpp)
  target_link_libraries(bw-callmux PRIVATE bw_platform)
  add_executable(bw-nursecall src/host/nursecall_host.cpp)
  target_link_libraries(bw-nursecall PRIVATE bw_platform)
  add_executable(bw-ward src/host/ward_host.cpp)
  target_link_libraries(bw-ward PRIVATE bw_platform)
  add_executable(bw-ncctl src/host/ncctl_host.cpp)
  target_link_libraries(bw-ncctl PRIVATE bw_platform)
endif()

if(BW_HAVE_VISION)
  set(EYE_SRC src/bin/eye_main.cpp)
  if(BW_EYE_FILE_INPUT)
    list(APPEND EYE_SRC src/vision/capture_file.cpp)
  else()
    list(APPEND EYE_SRC src/vision/capture_none.cpp)
  endif()
  if(BW_QNX)
    list(APPEND EYE_SRC src/qnx/capture_camapi.cpp src/qnx/eye_os_qnx.cpp)
  else()
    list(APPEND EYE_SRC src/host/eye_os_host.cpp)
  endif()
  add_executable(bw-eye ${EYE_SRC})
  target_link_libraries(bw-eye PRIVATE bw_vision bw_platform)
  if(BW_QNX)
    find_library(BW_CAMAPI_LIB camapi REQUIRED)                 # apk qnx-sf-camapi
    find_path(BW_CAMAPI_INC camera/camera_api.h REQUIRED)      # apk qnx-sf-base-dev
    target_include_directories(bw-eye PRIVATE ${BW_CAMAPI_INC})
    target_link_libraries(bw-eye PRIVATE ${BW_CAMAPI_LIB} ham secpol)
  endif()
endif()

# ---- nurse-station board (SDL2; on QNX the sdl2-compat apk over QNX Screen) ---
if(BW_BUILD_BOARD AND NOT BW_QNX_ROLE STREQUAL "eye")
  find_package(SDL2 CONFIG QUIET)
  if(NOT TARGET SDL2::SDL2)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
      pkg_check_modules(SDL2PC QUIET IMPORTED_TARGET sdl2)
    endif()
  endif()
  if(TARGET SDL2::SDL2)
    set(BW_SDL SDL2::SDL2)
  elseif(TARGET PkgConfig::SDL2PC)
    set(BW_SDL PkgConfig::SDL2PC)
  endif()
  if(BW_SDL)
    add_executable(bw-board src/board/board_main.cpp src/board/paint.cpp src/board/glyphs.cpp)
    target_include_directories(bw-board PRIVATE src/board third_party)
    target_link_libraries(bw-board PRIVATE bw_platform ${BW_SDL})
  else()
    message(STATUS "SDL2 not found: bw-board not built (set CMAKE_PREFIX_PATH to an SDL2 install)")
  endif()
endif()

# ---- tests --------------------------------------------------------------------
if(BW_BUILD_TESTS AND NOT BW_QNX)
  enable_testing()
  add_executable(bw-tests tests/doctest_entry.cpp tests/test_posture.cpp tests/test_callmux.cpp
    tests/test_relay_bank.cpp tests/test_relay_driver.cpp tests/test_protocol.cpp tests/test_config.cpp
    tests/test_seal.cpp tests/test_board.cpp src/host/eye_os_host.cpp)
  target_include_directories(bw-tests PRIVATE third_party src/board)
  target_link_libraries(bw-tests PRIVATE bw_core)
  add_test(NAME unit COMMAND bw-tests)
  if(BW_HAVE_VISION)
    add_executable(bw-vision-tests tests/doctest_entry.cpp tests/vision_cases.cpp)
    target_include_directories(bw-vision-tests PRIVATE third_party)
    target_link_libraries(bw-vision-tests PRIVATE bw_vision)
    add_test(NAME vision COMMAND bw-vision-tests WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  endif()
  # The CTI snippet is generated from system/slm/bedwatch.slm.xml; fail if someone edits one without the other.
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_FOUND)
    add_test(NAME cti_snippet COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/slm_to_cti.py --check)
  endif()
  add_test(NAME ward_replay COMMAND ${CMAKE_SOURCE_DIR}/tests/e2e_replay.sh ${CMAKE_BINARY_DIR}
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # Exit 77 = the dataset or models are not fetched: CTest reports "Skipped", not "Passed".
  set_tests_properties(ward_replay PROPERTIES SKIP_RETURN_CODE 77)
endif()
