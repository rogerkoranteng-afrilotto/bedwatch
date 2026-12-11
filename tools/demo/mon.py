#!/usr/bin/env python3
"""Send one command to the QEMU HMP monitor socket and wait for the prompt.
   mon.py <monitor.sock> 'screendump shot.ppm'"""
import socket, sys, time
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); s.settimeout(10)
buf = b""
while b"(qemu)" not in buf: buf += s.recv(65536)
s.sendall(sys.argv[2].encode() + b"\n")
buf = b""
while buf.count(b"(qemu)") < 1: buf += s.recv(65536)
s.close()
