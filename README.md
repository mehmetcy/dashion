# Dashion v0.2

Sport gauges for the car on a Nextion NX4024T032_011 (400×240): **boost**, **oil temperature**,
intake air, pedal, RPM, load and more. An ESP32 reads them from an ELM327 adapter over
Bluetooth Classic.

```
Car OBD-II port ── ELM327 ──(Bluetooth SPP)──► ESP32 ──(UART GPIO16/17)──► Nextion
```

## Screens

- **Splash**: animated gauge logo, DASHION, version, `created by: mehmetcy` (3 s). The adapter
  search already runs in the background.
- **Status bar** (20 px): car name (from the VIN) · page · link state (`LIVE 18/s`, `SCANNING`, ...).
- **SPORT**: big boost gauge with segment bar and MAX/MIN, oil temperature, intake air, pedal.
- **ENGINE**: RPM, load, coolant, throttle, ignition timing, MAF.
- **DRIVE**: speed, battery, fuel level, engine run time, outside temperature, adapter info.

Values turn amber/red at warning limits, blue when cold, grey when stale, `N/A` if the car
doesn't report them.

**Controls**: tap the left third of the screen for the previous page, anywhere else for the
next. BOOT button: short press = next page, hold 1.5 s = reset MAX/MIN, hold 6 s = forget the
adapter and scan again.

## Plug and play

1. On first start the ESP32 scans for Bluetooth devices whose names look like OBD adapters
   (OBD, ELM, V-LINK, Vgate, ...), tries each, and keeps the first one that answers like an
   ELM327.
2. The adapter's address is saved in flash; next time it connects directly (much faster).
   If it fails twice, it scans again.
3. It reads the car's supported PID list and the VIN (the maker becomes the car name).

## Speed: two cores

- **Core 0, OBD task** (`src/obd_task.cpp`): Bluetooth + ELM327. It polls only the metrics on
  the current page, each at its own rate: boost/RPM/pedal as fast as possible, temperatures
  once a second, battery every 2 s, fuel every 5 s, barometric pressure every minute. On CAN
  cars up to **6 PIDs go in one request**; if the adapter can't do that it falls back to single
  requests by itself.
- **Core 1, UI** (`src/ui.cpp`): draws on the Nextion. Only changed text and bar segments are
  sent; fast gauges are checked every 40 ms, slow ones every 250 ms.
- **Display flow control** (`src/nextion.cpp`): each drawing command waits for the display's
  answer to the previous one. The Nextion drops incoming bytes while it is busy drawing, and
  a lost quote or terminator prints junk like `,, ")`. Stress test: 11 500 commands, 0 errors,
  a full page change in about 340 ms. Serial console: `s` shows the link counters.
- `src/metrics.cpp`: the values shared between the cores, behind a spinlock.

## Build and flash

```
pio run -e dashion_demo -t upload    # simulated values, no car needed
pio run -e dashion -t upload         # real car
python tools/serial_log.py --seconds 30
```

`src/config.h`: optional car name / adapter name override, PIN, polling periods, font IDs.

The adapter must be **Bluetooth Classic** (SPP). BLE-only adapters (often sold for iPhone)
don't work with this code.

## Display file (nextion/dashion_v2.HMI)

The page is empty; the ESP32 draws everything. The HMI only provides fonts:

| ID | Height | Font | Characters |
|---|---|---|---|
| 0 | 16 | Arial | all (iso-8859-9) |
| 1 | 24 | Arial Bold | all |
| 2 | 32 | Arial Bold | all |
| 3 | 48 | Arial Bold | all |
| 4 | 72 | Arial Bold | only `0123456789.-NA/` |

Landscape 400×240, encoding iso-8859-9, `baud=115200` in Program.s. Upload through the ESP32:

```
cd tools/nextion_bridge && pio run -t upload && cd ../..
python tools/nextion_upload.py nextion/dashion_v2.tft --port COM8
pio run -e dashion_demo -t upload
```
