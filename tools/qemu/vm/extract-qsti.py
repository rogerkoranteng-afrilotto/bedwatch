#!/usr/bin/env python3
"""Extract the QNX 8.0 QEMU quick-start image (QSTI) outside the SDK and make a boot overlay.

  extract-qsti.py <dest>      e.g. ~/ward-vm/qsti

Reads the three split parts in ~/qnx800/images/qemu/ as one stream (never runs the bundled
unpack_qemu_image.sh, which untars inside the SDK), extracts with filter='data', punches holes in the
48 GB disk. The boot overlay is not made here (ward-boot-stock.sh expects it in the VM dir):
  qemu-img create -f qcow2 -b <dest>/qemu/output/disk-qemu.vmdk -F vmdk <vmdir>/qsti-overlay.qcow2
Recipe: research/QEMU-CAMERA.md section 1. Rewritten from that recipe on 2026-11-14 (the original
one-off script was not kept); not re-run end to end since, as that takes the 48 GB extract.
"""
import glob, io, os, subprocess, sys, tarfile


class Cat(io.RawIOBase):
    def __init__(self, paths):
        self.files = [open(p, "rb") for p in paths]
    def readable(self):
        return True
    def readinto(self, b):
        while self.files:
            n = self.files[0].readinto(b)
            if n:
                return n
            self.files.pop(0).close()
        return 0


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    dest = os.path.abspath(os.path.expanduser(sys.argv[1]))
    sdp = os.environ.get("QNX_SDP", os.path.expanduser("~/qnx800"))
    parts = sorted(glob.glob(os.path.join(sdp, "images/qemu/qnx_sdp8.0_qemu_quickstart_*.tar.gz.*")),
                   key=lambda p: int(p.rsplit(".", 1)[1]))
    if not parts:
        sys.exit("no quick-start parts under " + sdp + "/images/qemu")
    if dest.startswith(os.path.abspath(sdp)):
        sys.exit("refusing to extract inside the SDK")
    os.makedirs(dest, exist_ok=True)
    with tarfile.open(fileobj=io.BufferedReader(Cat(parts), 1 << 20), mode="r|gz") as t:
        t.extractall(dest, filter="data")
    disk = os.path.join(dest, "qemu/output/disk-qemu")
    if os.path.exists(disk):
        subprocess.run(["fallocate", "--dig-holes", disk], check=True)
    print("ok:", os.path.join(dest, "qemu/output"))


if __name__ == "__main__":
    main()
