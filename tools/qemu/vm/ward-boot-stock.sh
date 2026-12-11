#!/bin/bash
# Boot the QNX 8.0 quick-start image (QSTI) headless for bedwatch.
#   ward-boot-stock.sh [port]     (port defaults to BW_VM_PORT; all paths from ward-env.sh)
#   BW_VM_MEM  guest memory (default 2G; the codelab in docs/codelab/ runs in 1G)
# Runs in $BW_VM_DIR, which must hold qsti-overlay.qcow2, a qcow2 overlay on the QSTI disk that
# extract-qsti.py unpacks from ~/qnx800/images/qemu/*.tar.gz.* into $BW_QSTI.
# Writes go to qsti-overlay.qcow2; the extracted image stays untouched.
# serial console (root shell): unix socket serial.sock; QEMU monitor: monitor.sock (screendump)
. "$(dirname "$0")/ward-env.sh"
Q=$BW_QSTI; p=${1:-$BW_VM_PORT}
[ -f "$BW_VM_DIR/qsti-overlay.qcow2" ] || { echo "no $BW_VM_DIR/qsti-overlay.qcow2 (set BW_VM_DIR)" >&2; exit 1; }
mac=$(grep ^OPT_MACADDR $Q/options | cut -d"'" -f2)
cd "$BW_VM_DIR"
nohup qemu-system-x86_64 -pidfile qemu.pid -nographic \
 -chardev socket,id=ser0,path=serial.sock,server=on,wait=off,logfile=serial.log -serial chardev:ser0 \
 -monitor unix:monitor.sock,server,nowait \
 -m ${BW_VM_MEM:-2G} -smp 4 --enable-kvm --cpu host -drive file=qsti-overlay.qcow2,if=ide,id=drv0 \
 -netdev user,id=net0,hostfwd=tcp:127.0.0.1:$p-:22 -device virtio-net-pci,netdev=net0,mac=$mac \
 -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
 -vga none -device virtio-vga-gl -display egl-headless \
 -kernel $Q/ifs.bin > qemu.out 2>&1 &
for i in $(seq 120); do grep -aq "Startup complete\|login:\|# $" serial.log 2>/dev/null && break; sleep 1; done
echo "started (pid $(cat qemu.pid 2>/dev/null)), ssh port $p"
