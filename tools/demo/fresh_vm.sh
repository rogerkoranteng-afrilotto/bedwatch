#!/bin/bash
# Fresh quick-start VM for filming: stop OUR VM (pidfile), new overlay, boot -P 20 IFS with VNC,
# key for qnxuser, install tree (BUILDING.md §3 1b), probes for the lockdown session.
#   BW_VM_DIR BW_VM_PORT BW_VNC (default 42) BW_VM_MEM (default 1G)
set -euo pipefail
cd "$(dirname "$0")/../.."
. tools/qemu/vm/ward-env.sh
export BW_VNC=${BW_VNC:-42} BW_VM_MEM=${BW_VM_MEM:-1G}
if [ -f "$BW_VM_DIR/qemu.pid" ] && kill -0 "$(cat "$BW_VM_DIR/qemu.pid")" 2>/dev/null; then
  kill "$(cat "$BW_VM_DIR/qemu.pid")"; sleep 3
fi
[ -f "$BW_VM_DIR/qsti-overlay.qcow2" ] && mv "$BW_VM_DIR/qsti-overlay.qcow2" "$BW_VM_DIR/qsti-overlay.prev.qcow2"
qemu-img create -q -f qcow2 -b "$BW_QSTI/disk-qemu.vmdk" -F vmdk "$BW_VM_DIR/qsti-overlay.qcow2"
[ -f "$BW_VM_DIR/serial.log" ] && mv "$BW_VM_DIR/serial.log" "$BW_VM_DIR/serial.prev.log"
tools/qemu/vm/boot-ifs.sh "$BW_VM_DIR/ifs-P20.bin"
# first boot of a new overlay runs first_startup_checks (~1 min) before the login prompt
for i in $(seq 90); do grep -aq 'Configuring PAM' "$BW_VM_DIR/serial.log" && break; sleep 2; done; sleep 5
python3 tools/qemu/vm/serial-key.py >/dev/null
tools/qemu/vm/install_fresh.sh >/dev/null
( . "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh" >/dev/null; mkdir -p out/probe
  qcc -Vgcc_ntox86_64 -O2 -o out/probe/hamdet tools/qemu/probe/hamdet.c -lham )
tools/qemu/vm/ward-put.sh out/probe/hamdet tools/qemu/su_guess.py
echo "fresh VM ready on ssh $BW_VM_PORT, vnc :$BW_VNC"
