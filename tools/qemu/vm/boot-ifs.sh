#!/bin/bash
# Boot the QSTI disk with a different IFS (e.g. the -P 20 image from ward_ifs_cap20.sh).
#   boot-ifs.sh [ifs] [port]
#     ifs   defaults to $BW_IFS, else $BW_VM_DIR/ifs-P20.bin
#     port  defaults to BW_VM_PORT
#   BW_VM_MEM  guest memory (default 2G; the ward also runs in 1G)
#   BW_VNC     optional VNC display on 127.0.0.1 (e.g. 42 -> port 5942), used by tools/demo to film the board
# All other paths come from ward-env.sh (BW_VM_DIR, BW_QSTI), as in ward-boot-stock.sh.
# Writes go to $BW_VM_DIR/qsti-overlay.qcow2; serial.sock / monitor.sock / serial.log live there too.
. "$(dirname "$0")/ward-env.sh"
Q=$BW_QSTI
ifs=${1:-${BW_IFS:-$BW_VM_DIR/ifs-P20.bin}}; p=${2:-$BW_VM_PORT}; mem=${BW_VM_MEM:-2G}
ifs=$(cd "$(dirname "$ifs")" && pwd)/$(basename "$ifs")
[ -f "$ifs" ] || { echo "no IFS $ifs (run ward_ifs_cap20.sh or set BW_IFS)" >&2; exit 1; }
[ -f "$BW_VM_DIR/qsti-overlay.qcow2" ] || { echo "no $BW_VM_DIR/qsti-overlay.qcow2 (set BW_VM_DIR)" >&2; exit 1; }
mac=$(grep ^OPT_MACADDR $Q/options | cut -d"'" -f2)
cd "$BW_VM_DIR"
nohup qemu-system-x86_64 -pidfile qemu.pid -nographic \
 -chardev socket,id=ser0,path=serial.sock,server=on,wait=off,logfile=serial.log -serial chardev:ser0 \
 -monitor unix:monitor.sock,server,nowait \
 -m $mem -smp 4 --enable-kvm --cpu host -drive file=qsti-overlay.qcow2,if=ide,id=drv0 \
 -netdev user,id=net0,hostfwd=tcp:127.0.0.1:$p-:22 -device virtio-net-pci,netdev=net0,mac=$mac \
 -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
 -vga none -device virtio-vga-gl -display egl-headless ${BW_VNC:+-vnc 127.0.0.1:$BW_VNC} \
 -kernel "$ifs" > qemu.out 2>&1 &
for i in $(seq 120); do grep -aq "Startup complete\|login:\|# $" serial.log 2>/dev/null && break; sleep 1; done
echo "started (pid $(cat qemu.pid 2>/dev/null)) with $ifs, ssh port $p"
