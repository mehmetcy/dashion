# Dashion v0.2

Sport gauges for the car: an ESP32 reads live data (boost, oil temperature, RPM and more) and
trouble codes (DTC) from an ELM327 Bluetooth adapter and shows them on a Nextion NX4024T032
display. Works with any OBD-II car.

**Read only:** Dashion only reads from the car. It never clears codes or writes anything;
such requests are blocked in the firmware.

## Wiring

| Nextion | ESP32 |
|---|---|
| 5V | 5V / VIN |
| GND | GND |
| TX | GPIO16 |
| RX | GPIO17 |

The ELM327 can be **Bluetooth Classic** or **BLE** (Bluetooth 4.0). WiFi adapters don't work.

## Setup

1. Upload the display file (`nextion/dashion_v2.tft`) through the ESP32:
   ```
   cd tools/nextion_bridge && pio run -t upload && cd ../..
   python tools/nextion_upload.py nextion/dashion_v2.tft --port COM8
   ```
2. Flash the firmware:
   ```
   pio run -e dashion -t upload        # car
   pio run -e dashion_demo -t upload   # demo, simulated values
   ```
3. Plug the adapter into the car and turn the ignition on. Dashion finds the adapter by itself
   and remembers it for next time.

## Use

- Pages: SPORT, ENGINE, DRIVE, DTC. Tap the right side of the screen for the next page, the
  left side for the previous one.
- DTC page: check engine lamp status and stored, pending and permanent codes with a short
  description. When there are codes, the status bar shows a CHECK ENGINE warning on every page.
- BOOT button: short press = next page, hold 1.5 s = reset MAX/MIN, hold 6 s = forget the
  adapter and search again.
- Logs: `python tools/serial_log.py --seconds 60`
