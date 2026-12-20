# Project status and working notes

Status notes, so work can carry on from any computer. Build and install steps are in README.md, wiring is in CatGenieESP32/docs/WIRING.md.

## Hardware state (2026-12-19)

- Controller: LILYGO T-Relay-8 (ESP32, 8 relays), powered by a 110 V-to-5 V supply into USB-C.
- Firmware 2.11.0 runs on the board. It records cat visits (Home > Cat visits, /api/visits), and in probe mode water at the probes always closes the valve. Page at http://catgenie.local.
- Relays: dryer on K5 (IO21), bowl motor power on K2 (IO32). The scoop direction relay K1 is wired reversed, so the firmware turns K1 on to raise the arm (since 2.3.1).
- IO35/IO36 (dryer fuse, valve feedback) float while unwired and read "power seen". That's expected until they're wired.
- The board has no clock battery. Time comes from NTP.

## Sensors

Nothing is wired to the CatGenie yet: no sensors, no mains loads, no overflow cut-off.

- **Cat:** the original cat sensor is broken. A VL53L0X laser module (board marked "VL53L0XV2") is being wired. Wiring: VIN 3V3, GND, SDA IO23, SCL IO14 (moved from IO22 in 2.9.1 because its header pin broke off), XSHUT and GPIO1 left open; aim down at the bowl from the hood top, or across the entrance, with no plastic over its face. Then Settings > Sensors > VL53L0X, and set "Cat is closer than" below the empty reading with the bowl turning. The cat sensor setting is VL53L0X on the board. The first sensor from a 4-pack never answered on IO22; it may be faulty.
- **Water:** two metal probes, on/off only. "Metal probe water sensor" is already on in Settings. Probe A on IO26 through 330 ohm, probe B on IO34 with 10k to GND. Starting levels: dirty 60, empty 78, full 108, then calibrate dry vs. wet. The board still had the optical defaults (350/580/850) on 2026-12-19: dry reads 44. Use Settings > Sensors > "Probes are dry now" / "Probes are in water now" to fill in the levels, and save before the water supply is connected. The previous setup needed up to about 145 s to fill, but the firmware caps the valve at 120 s, so check the real fill time.
- **Scoop arm position (proposed, not approved):** two waterproof reed switches with a magnet on the arm, top on a free pin, not IO14 (now the VL53L0X clock), bottom on IO39 (10k to 3V3). Firmware would stop at each end and raise an error on a jam. Ask before building it.

## Flood failsafe (ideas, not built)

The water must be stopped without relying on the ESP32:

1. A float switch at the highest safe bowl level, in series with the water valve's power.
2. A battery auto-shutoff valve on the supply line, with a floor leak puck.
3. Optional: a floor leak probe on a spare input that stops everything and sends an alert.

Metal probes: titanium, graphite or 316 stainless only, and never on steady DC. Bring these up when the valve gets wired, but don't build anything until asked.

## How to work on this repo

- Commit straight to `main`, no branches. Commit only when asked, push only when asked.
- Ask before flashing the board. Never flash while a cleaning runs: `/api/status` must show `"state":0`. The idle timer stops in Test mode by design, so a stopped timer doesn't mean the board has frozen.
- Over-the-air update: `curl -H 'X-CatGenie: 1' -F fw=@.pio/build/trelay8/firmware.bin http://catgenie.local/api/update`. It takes about a minute to restart. catgenie.local sometimes misses a request, so retry before calling it offline.
- PlatformIO isn't installed system-wide. Build from a throwaway venv: `python3 -m venv /tmp/piovenv && /tmp/piovenv/bin/pip install platformio && /tmp/piovenv/bin/pio run -e trelay8` in CatGenieESP32.
- USB flashing needs the LILYGO T-U2T adapter (shows as /dev/ttyACM0). A plain USB-C cable gives power only.
- `/api/board` and `/api/system` report CPU, memory, stacks, network and reset reason. Check them when diagnosing.
- No page password, and Bluetooth Wi-Fi setup needs no button press. Both are deliberate choices, so don't re-add or warn about them.

## Page and feature preferences

- New features go alongside existing ones, never replacing them. The built-in cleaning programs stay unchanged by default.
- Times are shown as am/pm, never 24-hour.
- Show progress and timers for everything that runs, so a stuck step is visible.
- Node-RED style visual flows. Keep the current colours and style of the page.
