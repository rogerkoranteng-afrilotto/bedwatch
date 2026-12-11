#!/bin/bash
# Runs every step of docs/codelab/README.md in order, from a new overlay, and rewrites
# docs/codelab/outputs/. Paths and port come from tools/qemu/vm/ward-env.sh (BW_VM_DIR, BW_QSTI,
# BW_VM_PORT, BW_VM_KEY); BW_VM_MEM defaults to 1G here. It deletes BW_VM_DIR's overlay and key
# first, so it refuses to run unless CODELAB_FRESH=1 is set: point BW_VM_DIR at a codelab-only dir.
# CODELAB_OUT picks where the step logs go (default docs/codelab/outputs). At the end
# check_outputs.py checks every step against the README and exits with the number of failures.
set -u
cd "$(dirname "$0")/../.."
. tools/qemu/vm/ward-env.sh
export BW_VM_DIR BW_QSTI BW_VM_PORT BW_VM_KEY BW_VM_MEM=${BW_VM_MEM:-1G}
[ "${CODELAB_FRESH:-}" = 1 ] || { echo "set CODELAB_FRESH=1 to replace $BW_VM_DIR/qsti-overlay.qcow2 and $BW_VM_KEY" >&2; exit 1; }
mkdir -p "$BW_VM_DIR"
O=${CODELAB_OUT:-docs/codelab/outputs}; mkdir -p $O
G=docs/codelab/guest
. ${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh >/dev/null
show() { echo "\$ $*"; }
# 1 clean VM
rm -f $BW_VM_DIR/qsti-overlay.qcow2 $BW_VM_DIR/serial.log $BW_VM_DIR/ward_key $BW_VM_DIR/ward_key.pub
{
show 'qemu-img create -q -f qcow2 -F vmdk -b $BW_QSTI/disk-qemu.vmdk $BW_VM_DIR/qsti-overlay.qcow2'
qemu-img create -q -f qcow2 -F vmdk -b $BW_QSTI/disk-qemu.vmdk $BW_VM_DIR/qsti-overlay.qcow2
show "ssh-keygen -q -t ed25519 -N '' -f \$BW_VM_KEY"
ssh-keygen -q -t ed25519 -N '' -f $BW_VM_KEY
show 'BW_VM_MEM=1G tools/qemu/vm/ward-boot-stock.sh'
tools/qemu/vm/ward-boot-stock.sh
for i in $(seq 30); do grep -aq 'login:' $BW_VM_DIR/serial.log && break; sleep 5; done
sleep 5
show 'python3 tools/qemu/vm/serial-key.py'
python3 tools/qemu/vm/serial-key.py >/dev/null; echo "(key installed for qnxuser)"
show "tools/qemu/vm/ward-login.sh 'uname -a; id; ls /dev/sensor; ls /proc/ham'"
tools/qemu/vm/ward-login.sh 'uname -a; id; ls /dev/sensor; ls /proc/ham'
} 2>&1 | sed "s#$HOME/#~/#g" | tee $O/01-boot.txt
# 2 clip
rm -f out/codelab/bed.mov out/codelab/frame0.raw out/codelab/camwatch
{
show 'tools/make_mov.sh "data/raw/gmdcsa24/Subject 3/ADL/03.mp4" out/codelab/bed.mov'
tools/make_mov.sh "data/raw/gmdcsa24/Subject 3/ADL/03.mp4" out/codelab/bed.mov
show 'ls -l out/codelab/bed.mov'; ls -l out/codelab/bed.mov | awk '{print $5, $NF}'
show 'ffmpeg -v error -i out/codelab/bed.mov -frames:v 1 -c:v copy -f rawvideo -y out/codelab/frame0.raw'
ffmpeg -v error -i out/codelab/bed.mov -frames:v 1 -c:v copy -f rawvideo -y out/codelab/frame0.raw
show 'od -An -tu1 -N4 out/codelab/frame0.raw'; od -An -tu1 -N4 out/codelab/frame0.raw
} 2>&1 | tee $O/02-clip.txt
# 3 build
{
show '. ~/qnx800/qnxsdp-env.sh; S=~/qnx-sysroot-x86_64'
S=${QNX_SYSROOT_PREFIX:-$HOME/qnx-sysroot-}x86_64
show 'qcc -Vgcc_ntox86_64 -O2 -Wall -Wextra -I$S/usr/include -o out/codelab/camwatch docs/codelab/camwatch.c -L$S/usr/lib -lcamapi -Bstatic -lham -Bdynamic'
qcc -Vgcc_ntox86_64 -O2 -Wall -Wextra -I$S/usr/include -o out/codelab/camwatch docs/codelab/camwatch.c -L$S/usr/lib -lcamapi -Bstatic -lham -Bdynamic && echo "(no warnings)"
show 'ntox86_64-readelf -d out/codelab/camwatch | grep NEEDED'
ntox86_64-readelf -d out/codelab/camwatch | grep NEEDED
} 2>&1 | tee $O/03-build.txt
# 4 ship
{
show 'tools/qemu/vm/ward-put.sh out/codelab/camwatch out/codelab/bed.mov $QNX_TARGET/x86_64/usr/sbin/ham docs/codelab/sensor_codelab.conf docs/codelab/camwatch.slm.xml'
tools/qemu/vm/ward-put.sh out/codelab/camwatch out/codelab/bed.mov $QNX_TARGET/x86_64/usr/sbin/ham docs/codelab/sensor_codelab.conf docs/codelab/camwatch.slm.xml && echo "(copied to ~qnxuser)"
show "tools/qemu/vm/rsu.sh < $G/4-install.sh"; tools/qemu/vm/rsu.sh < $G/4-install.sh
} 2>&1 | tee $O/04-install.txt
{ show "tools/qemu/vm/rsu.sh < $G/5-sensor.sh"; tools/qemu/vm/rsu.sh < $G/5-sensor.sh; } 2>&1 | tee $O/05-sensor.txt
{ C='/data/codelab/camwatch 2 & sleep 3; kill $!'; show "tools/qemu/vm/ward-login.sh '$C'"; tools/qemu/vm/ward-login.sh "$C"; } 2>&1 | tee $O/06-first-frames.txt
{ show "tools/qemu/vm/rsu.sh < $G/7-ham-slm.sh"; timeout 60 tools/qemu/vm/rsu.sh < $G/7-ham-slm.sh; } 2>&1 | tee $O/07-ham-slm.txt
sleep 3
{ show "tools/qemu/vm/rsu.sh < $G/8-stall-reader.sh"; timeout 60 tools/qemu/vm/rsu.sh < $G/8-stall-reader.sh; } 2>&1 | tee $O/08-stall-reader.txt
sleep 2
{ show "tools/qemu/vm/rsu.sh < $G/9-quiet-camera.sh"; timeout 60 tools/qemu/vm/rsu.sh < $G/9-quiet-camera.sh; } 2>&1 | tee $O/09-quiet-camera.txt
{ show "tools/qemu/vm/rsu.sh < $G/10-kill-priority.sh"; timeout 120 tools/qemu/vm/rsu.sh < $G/10-kill-priority.sh; } 2>&1 | tee $O/10-kill-priority.txt
{ show "tools/qemu/vm/rsu.sh < $G/11-stop.sh"; timeout 60 tools/qemu/vm/rsu.sh < $G/11-stop.sh
  show 'kill $(cat $BW_VM_DIR/qemu.pid)'; kill $(cat $BW_VM_DIR/qemu.pid); sleep 3; echo "(VM stopped)"; } 2>&1 | tee $O/11-stop.txt
python3 -I docs/codelab/check_outputs.py $O | tee $O/checks.txt
exit ${PIPESTATUS[0]}
