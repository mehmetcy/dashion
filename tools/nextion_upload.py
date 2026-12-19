"""Nextion .tft dosyasini ESP32 koprusu (nextion_bridge) uzerinden yukler.

Kullanim:
    python tools/nextion_upload.py nextion/hava_durumu.tft [--port COM8] [--baud 115200]

Nextion Editor'un kendi Upload penceresi COM portu acarken ESP32'yi resetleyebilir;
bu arac DTR/RTS hatlarina dokunmaz ve Nextion yukleme protokolunu (v1.0) uygular:
connect -> whmi-wri <boyut>,<baud>,0 -> 4096 baytlik parcalar, her biri 0x05 ile onaylanir.
"""
import argparse
import os
import sys
import time

import serial

END = b"\xff\xff\xff"
CHUNK = 4096


def read_until(s, pred, timeout):
    buf = b""
    t0 = time.time()
    while time.time() - t0 < timeout:
        buf += s.read(256)
        if pred(buf):
            return buf
    return buf


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("tft")
    ap.add_argument("--port", default="COM8")
    ap.add_argument("--baud", type=int, default=115200)
    args = ap.parse_args()

    data = open(args.tft, "rb").read()
    size = len(data)
    print(f"{args.tft}: {size} bayt")

    s = serial.Serial()
    s.port = args.port
    s.baudrate = args.baud
    s.timeout = 0.05
    s.dtr = False
    s.rts = False
    s.open()
    time.sleep(0.3)
    s.reset_input_buffer()

    # 1) Baglan
    s.write(END + b"connect" + END)
    r = read_until(s, lambda b: b"comok" in b and b.endswith(END), 2)
    if b"comok" not in r:
        sys.exit(f"Ekran yanit vermedi: {r!r}\n(kopru yuklu mu, kablolar dogru mu?)")
    info = r[r.index(b"comok"):].split(END)[0].decode(errors="replace")
    print("Ekran:", info)
    time.sleep(0.2)
    s.reset_input_buffer()

    # 2) Yukleme komutu
    s.write(b"sleep=0" + END)
    time.sleep(0.1)
    s.write(f"whmi-wri {size},{args.baud},0".encode() + END)
    r = read_until(s, lambda b: b"\x05" in b, 5)
    if b"\x05" not in r:
        sys.exit(f"Ekran yuklemeyi kabul etmedi: {r!r}")

    # 3) Veri
    t0 = time.time()
    sent = 0
    while sent < size:
        chunk = data[sent:sent + CHUNK]
        s.write(chunk)
        sent += len(chunk)
        r = read_until(s, lambda b: b"\x05" in b, 10)
        if b"\x05" not in r:
            sys.exit(f"\n{sent} baytta onay gelmedi: {r!r}")
        pct = sent * 100 // size
        rate = sent / max(time.time() - t0, 0.001) / 1024
        print(f"\r  %{pct:3d}  {sent}/{size} bayt  {rate:.1f} KB/s", end="", flush=True)

    print(f"\nTamam ({time.time() - t0:.0f} sn). Ekran kendini yeniden baslatacak.")
    s.close()


if __name__ == "__main__":
    main()
