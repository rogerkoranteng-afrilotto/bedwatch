#!/bin/sh
# Start bedwatch the way it ships on the QEMU quick-start image. Run as root,
# after qsti_sensor.sh.
#   1. lock the image down (qsti_close_doors.sh): no way back to root for qnxuser;
#   2. push bedwatch's security policy (etc/ward-policy.bin, qsti_policy_blob.sh);
#   3. start our own SLM instance (/dev/slm-bedwatch) in bw_slm_t. It starts each
#      component in its own type and uid: the two servers non-root, every eye in
#      bw_eye_t, which seals itself into bw_eye_sealed_t once its models and
#      camera are open (slog2 "sealed (pid N)").
# A reboot drops the policy; run this again after one.
B=/data/bedwatch
sh $B/qsti_close_doors.sh >/dev/null || { echo "lockdown failed" >&2; exit 1; }
sh $B/qsti_secpol_start.sh || { echo "policy start failed" >&2; exit 1; }
