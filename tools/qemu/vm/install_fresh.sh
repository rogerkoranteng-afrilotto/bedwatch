#!/bin/bash
# Put the bedwatch install tree on a FRESH quick-start disk (new qsti-overlay.qcow2),
# from the repo's own build outputs, before the lockdown (qnxuser still has sudo).
#   tools/qemu/vm/install_fresh.sh [build-dir-prefix]     (default build-qnx-x86_64)
# Needs: tools/build_qnx.sh x86_64 done (…-control, …-eye), the vendored sysroot at
# ~/qnx-sysroot-x86_64 (BW_SYSROOT), ~/qnx800 (QNX_SDP), out/mov-bgra/bedwatch-bed{1..4}.mov
# (tools/make_mov.sh), models/ and assets/fonts from BUILDING.md section 1, the VM booted and
# serial-key.py run. The ward is then started under the policy by qsti_start_ward.sh.
# Writes a staging tree in $BW_VM_DIR/stage, ships one tar as qnxuser,
# unpacks it as root to /data/bedwatch and /data/share/sensor.
set -euo pipefail
cd "$(dirname "$0")/../../.."
. tools/qemu/vm/ward-env.sh
P=${1:-build-qnx-x86_64}; SR=${BW_SYSROOT:-$HOME/qnx-sysroot-x86_64}; SDP=${QNX_SDP:-$HOME/qnx800}
T=$SDP/target/qnx/x86_64
St=$BW_VM_DIR/stage-$(date +%Y%m%d-%H%M%S); B=$St/data/bedwatch
mkdir -p $B/bin $B/etc $B/lib $B/models $B/fonts $B/log $St/data/share/sensor
cp $P-control/bw-contacts $P-control/bw-nursecall $P-control/bw-callmux $P-control/bw-board $B/bin/
cp $P-eye/bw-eye $B/bin/
# The pad race (tools/padrace/): bw-track runs the eye's models over a raw clip, bw-eval scores it.
cp $P-eye/bw-track $P-control/bw-eval $B/bin/
mkdir -p $B/padrace
cp data/labels/gmdcsa24.csv data/labels/zones.csv config/thresholds.conf tools/padrace/race_tracks.sh $B/padrace/
cp system/bin/bw-ham $B/bin/
cp $T/usr/sbin/ham $B/bin/
if [ ! -x out/probe/bw-hog ]; then
    ( . $SDP/qnxsdp-env.sh >/dev/null; mkdir -p out/probe; qcc -Vgcc_ntox86_64 -O2 -o out/probe/bw-hog tools/qemu/probe/bw_spin.c )
fi
cp out/probe/bw-hog $B/bin/
cp system/etc/bedwatch/ward.conf system/etc/bedwatch/sensor_bedwatch.conf config/thresholds.conf $B/etc/
# The ward runs under bedwatch's security policy (qsti_start_ward.sh pushes it):
# the SLM config with every component's type and uid, the compiled policy, and the
# small typed QNX6 volume the seal check writes to (qsti_seal_check.sh).
python3 tools/qemu/make_slm_qsti.py system/slm/bedwatch.slm.xml out/bedwatch-qsti.slm.xml
tools/qemu/qsti_policy_blob.sh out/ward-policy.bin
( . $SDP/qnxsdp-env.sh >/dev/null; mkqnx6fsimg tools/qemu/vault/vault.build out/vault.img )
cp out/bedwatch-qsti.slm.xml out/ward-policy.bin out/vault.img $B/etc/
cp models/yolox_tiny.onnx models/rtmpose-t-body7.onnx $B/models/
cp assets/fonts/*.ttf $B/fonts/
while read -r l; do
    for d in $SR/usr/lib $T/usr/lib $T/lib; do [ -e $d/$l ] && { cp -L $d/$l $B/lib/; break; }; done
    [ -e $B/lib/$l ] || { echo "missing lib $l" >&2; exit 1; }
done < tools/qemu/vm/target-libs.txt
cp tools/qemu/qsti_*.sh tools/qemu/run_ward_qsti.sh $B/
cp out/mov-bgra/bedwatch-bed{1,2,3,4}.mov $St/data/share/sensor/
tar -C $St -cf $St.tar data
tools/qemu/vm/ward-put.sh $St.tar
tools/qemu/vm/rsu.sh "cd / && tar -xf ~qnxuser/$(basename $St.tar) && rm ~qnxuser/$(basename $St.tar) && ls /data/bedwatch /data/bedwatch/bin && du -sh /data/bedwatch"
