# Dashion v0.2

Sport gauges for the car: an ESP32 reads live data (boost, oil temperature, RPM and more) from
an ELM327 Bluetooth adapter and shows it on a Nextion NX4024T032 display.

## Wiring

| Nextion | ESP32 |
|---|---|
| 5V | 5V / VIN |
| GND | GND |
| TX | GPIO16 |
| RX | GPIO17 |

The ELM327 must be **Bluetooth Classic**. BLE-only adapters don't work.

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

- Tap the right side of the screen for the next page, the left side for the previous one.
- BOOT button: short press = next page, hold 1.5 s = reset MAX/MIN, hold 6 s = forget the
  adapter and search again.
- Logs: `python tools/serial_log.py --seconds 60`
