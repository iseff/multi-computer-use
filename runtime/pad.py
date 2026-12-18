"""A Foot client that accepts literal text only. Never interpret it as shell input."""
import os
import socket
import sys
import tty

sock = socket.socket(socket.AF_UNIX)
sock.connect(sys.argv[1])
tty.setraw(0)
while chunk := os.read(0, 1024):
    sock.sendall(chunk)
    os.write(1, chunk.replace(b"\r", b"\r\n"))
