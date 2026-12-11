#!/usr/bin/env bash
# Compile system/secpol/bedwatch.secpol with the SDP's secpolcompile (host).
# qsti-image-bw.secpol stands in for the image policy's own type declarations.
set -euo pipefail
cd "$(dirname "$0")/.."
source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh" >/dev/null
out=${1:-build-qnx-secpol.bin}
secpolcompile -o "$out" system/secpol/qsti-image-bw.secpol system/secpol/bedwatch.secpol
echo "secpolcompile ok: $out ($(stat -c %s "$out") bytes)"
