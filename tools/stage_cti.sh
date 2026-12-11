#!/usr/bin/env bash
# Stage a QNX build into a checkout of the Custom Target Image builder
# (https://gitlab.com/qnx/custom-target-image-builds/repo) so `make TARGET=qemu`
# bakes bedwatch into the image and SLM starts it at boot.
#   tools/stage_cti.sh build-qnx-x86_64 ~/cti
set -euo pipefail
BUILD="$1"; CTI="$2"
cd "$(dirname "$0")/.."
S="$CTI/system/bedwatch"
mkdir -p "$S/bin" "$S/etc/bedwatch" "$S/models" "$S/fonts" "$S/clips" "$CTI/system/data/share/sensor"
for b in bw-eye bw-callmux bw-contacts bw-nursecall bw-board; do cp "$BUILD/$b" "$S/bin/"; done
cp system/bin/bw-ham "$S/bin/"
cp system/etc/bedwatch/ward.conf config/thresholds.conf "$S/etc/bedwatch/"
cp models/yolox_tiny.onnx models/rtmpose-t-body7.onnx "$S/models/"
cp assets/fonts/*.ttf "$S/fonts/"
D=data/raw/gmdcsa24
cp "$D/Subject 2/ADL/16.mp4" "$S/clips/S2-ADL-16.mp4"
cp "$D/Subject 3/Fall/18.mp4" "$S/clips/S3-Fall-18.mp4"
cp "$D/Subject 4/ADL/04.mp4" "$S/clips/S4-ADL-04.mp4"
tools/make_mov.sh "$D/Subject 3/ADL/03.mp4" "$CTI/system/data/share/sensor/bedwatch-bed1.mov"
cp system/cti/snippets/* "$CTI/snippets/"
mkdir -p "$CTI/system/etc/config/qemu/sensor"
cp system/cti/etc/config/qemu/sensor/sensor_qemu.conf "$CTI/system/etc/config/qemu/sensor/"
echo "staged into $CTI; add onnxruntime, opencv and sdl2-compat to targets/qemu/world.preinstall_x86_64, then: make TARGET=qemu"
