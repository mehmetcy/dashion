"""ESP32'yi resetleyip seri logu belirli bir sure okur.

Kullanim: python tools/serial_log.py [--port COM8] [--seconds 20] [--no-reset]
"""
import argparse
import time

import serial

ap = argparse.ArgumentParser()
ap.add_argument("--port", default="COM8")
ap.add_argument("--seconds", type=float, default=20)
ap.add_argument("--no-reset", action="store_true")
args = ap.parse_args()

s = serial.Serial()
s.port = args.port
s.baudrate = 115200
s.timeout = 0.1
s.dtr = False
s.rts = False
s.open()
if not args.no_reset:
    s.rts = True
    time.sleep(0.1)
    s.rts = False
t0 = time.time()
while time.time() - t0 < args.seconds:
    b = s.read(4096)
    if b:
        print(b.decode(errors="replace"), end="", flush=True)
s.close()
