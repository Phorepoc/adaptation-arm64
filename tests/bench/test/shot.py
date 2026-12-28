# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# shot.py <monitor socket> <png> -- a picture of the emulator's screen through its monitor
import socket
import sys
import time

s = socket.socket(socket.AF_UNIX)
s.connect(sys.argv[1])
s.settimeout(5)
time.sleep(0.5)
s.sendall(("screendump %s -f png\n" % sys.argv[2]).encode())
time.sleep(2)
