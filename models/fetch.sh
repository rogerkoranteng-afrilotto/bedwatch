#!/usr/bin/env bash
# Fetch the two ONNX models the eye runs (not committed: 33 MB of binary).
#   RTMPose-t body7 256x192  Apache-2.0, OpenMMLab MMPose
#   YOLOX-tiny 416x416       Apache-2.0, Megvii
# On the QNX target copy the same two files to /system/share/bedwatch/models.
set -euo pipefail
cd "$(dirname "$0")"
RTMPOSE_ZIP="https://download.openmmlab.com/mmpose/v1/projects/rtmposev1/onnx_sdk/rtmpose-t_simcc-body7_pt-body7_420e-256x192-026a1439_20230504.zip"
YOLOX_URL="https://github.com/Megvii-BaseDetection/YOLOX/releases/download/0.1.1rc0/yolox_tiny.onnx"
if [[ ! -f rtmpose-t-body7.onnx ]]; then
  tmp="$(mktemp -d)"
  curl -fsSL -o "$tmp/rtmpose.zip" "$RTMPOSE_ZIP"
  unzip -q -o "$tmp/rtmpose.zip" -d "$tmp"
  find "$tmp" -name end2end.onnx -exec cp {} rtmpose-t-body7.onnx \;
  rm -r "$tmp"
fi
[[ -f yolox_tiny.onnx ]] || curl -fsSL -o yolox_tiny.onnx "$YOLOX_URL"
sha256sum -c - <<'SUMS'
a6c2f6a3896a4d51131d14d7a80a3d08b50f559af5a58a45d5b098aef510a70f  rtmpose-t-body7.onnx
427cc366d34e27ff7a03e2899b5e3671425c262ea2291f88bb942bc1cc70b0f7  yolox_tiny.onnx
SUMS
