#!/usr/bin/env bash
# Cross-build every bedwatch process for QNX 8.0: two trees per architecture,
# one per compiler (BUILDING.md "Two compilers"). Logs go to results/qnx-build/.
#   tools/build_qnx.sh [x86_64|aarch64le ...]
# QNX_SDP (default ~/qnx800); apk sysroot per arch at ${QNX_SYSROOT_PREFIX}<arch>
# (QNX_SYSROOT_PREFIX default ~/qnx-sysroot-), made by tools/apkroot/bw_apkroot.py.
set -euo pipefail
cd "$(dirname "$0")/.."
# shellcheck disable=SC1091
source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh" >/dev/null
archs=("$@"); [ ${#archs[@]} -eq 0 ] && archs=(x86_64 aarch64le)
mkdir -p results/qnx-build
for arch in "${archs[@]}"; do
  for route in control eye; do
    if [ "$route" = control ]; then tc=cmake/nto-$arch-qcc.cmake; else tc=cmake/nto-$arch-clang.cmake; fi
    b=build-qnx-$arch-$route
    log=results/qnx-build/build-$arch-$route.log
    { echo "## $(date -u +%FT%TZ) $arch $route toolchain=$tc"
      cmake -B "$b" -DCMAKE_TOOLCHAIN_FILE="$tc" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
            -DQNX_SYSROOT="${QNX_SYSROOT_PREFIX:-$HOME/qnx-sysroot-}$arch"
      cmake --build "$b" -j2 --clean-first
    } > "$log" 2>&1 || { echo "FAILED: $arch $route (see $log)"; exit 1; }
    sed -i "s|$PWD/|./|g; s|$HOME/|~/|g" "$log"   # keep the build host's paths out of the log
    w=$(grep -c "warning:" "$log" || true)
    echo "$arch $route: ok, $w warning lines -> $log"
  done
done
