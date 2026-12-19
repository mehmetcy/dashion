"""Resets the ESP32 and reads its serial log for a while.

The log is shown on screen and also saved to logs/dashion_<date>_<time>.txt

Usage: python tools/serial_log.py [--port COM8] [--seconds 20] [--no-reset]
"""
import argparse
import datetime
import pathlib
import time

import serial

ap = argparse.ArgumentParser()
ap.add_argument("--port", default="COM8")
ap.add_argument("--seconds", type=float, default=20)
ap.add_argument("--no-reset", action="store_true")
args = ap.parse_args()

logs = pathlib.Path(__file__).resolve().parent.parent / "logs"
logs.mkdir(exist_ok=True)
path = logs / datetime.datetime.now().strftime("dashion_%Y%m%d_%H%M%S.txt")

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
with open(path, "w", encoding="utf-8", newline="") as f:
    t0 = time.time()
    try:
        while time.time() - t0 < args.seconds:
            b = s.read(4096)
            if b:
                text = b.decode(errors="replace")
                print(text, end="", flush=True)
                f.write(text)
                f.flush()
    except KeyboardInterrupt:
        pass
s.close()
print(f"\nLog saved: {path}")
