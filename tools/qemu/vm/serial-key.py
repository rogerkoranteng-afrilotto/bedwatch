#!/usr/bin/env python3
"""Install $BW_VM_KEY.pub (default ~/ward-vm/ward_key.pub) for qnxuser over the QSTI serial console (root's baked-in keys are not ours).

  serial-key.py [<vmdir>/serial.sock]     (default $BW_VM_DIR/serial.sock, BW_VM_DIR default ~/ward-vm)

Logs in as qnxuser/qnxuser on the console ward-boot-stock.sh exposes, appends the key to
~qnxuser/.ssh/authorized_keys if it is not there yet, and logs out.
Recipe: research/QEMU-CAMERA.md section 3. Rewritten from that recipe on 2026-11-14.
"""
import os, socket, sys, time

vm_dir = os.environ.get("BW_VM_DIR") or os.path.expanduser("~/ward-vm")
sock_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(vm_dir, "serial.sock")
key_path = (os.environ.get("BW_VM_KEY") or os.path.expanduser("~/ward-vm/ward_key")) + ".pub"
key = open(key_path).read().strip()
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.connect(sock_path)
s.settimeout(0.5)


def send(line, wait=1.5):
    s.sendall(line.encode() + b"\r")
    end, out = time.time() + wait, b""
    while time.time() < end:
        try:
            out += s.recv(4096)
        except socket.timeout:
            pass
    return out.decode(errors="replace")


out = send("", 1.5)
if "login:" in out or "ogin" in send("", 1.0):
    send("qnxuser", 1.5)
    send("qnxuser", 3.0)
send("mkdir -p ~qnxuser/.ssh && chmod 700 ~qnxuser/.ssh")
k = "~qnxuser/.ssh/authorized_keys"
send(f"grep -qF '{key.split()[1]}' {k} 2>/dev/null || echo '{key}' >> {k}; chmod 600 {k}")
print(send(f"grep -c '{key.split()[1]}' {k}", 2.0).strip().splitlines()[-2:])
send("exit", 1.0)
