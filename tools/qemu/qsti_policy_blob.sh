#!/usr/bin/env bash
# Compile the policy pushed at run time on the QEMU quick-start image (host side).
#   tools/qemu/qsti_policy_blob.sh [out.bin]
set -euo pipefail
cd "$(dirname "$0")/../.."
source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh" >/dev/null
out=${1:-out/ward-policy.bin}
mkdir -p "$(dirname "$out")"
# image-types first (the system types bedwatch.secpol names), then bedwatch,
# then the QSTI additions; -m keeps it mutable so it can be pushed again.
secpolcompile -m -o "$out" system/secpol/qsti-image-bw.secpol system/secpol/bedwatch.secpol system/secpol/qsti-ward-additions.secpol
echo "ok: $out ($(stat -c %s "$out") bytes)"
