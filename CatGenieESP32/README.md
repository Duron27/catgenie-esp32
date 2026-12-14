# CatGenie controller for the LILYGO T-Relay-8 (ESP32)

A port of MyCATControl (Arduino MKR1000) with a new web page. It uses the original cleaning programs unchanged.

**Status:** tested against a simulated machine. Runs on a real board; not yet connected to a real CatGenie.

## Try it without hardware

    make sim SPEED=20      # then open http://localhost:8080
    make test

## Install

1. Install PlatformIO (`pip install platformio`).
2. **Unplug mains power.** Connect LILYGO's T-U2T adapter to the board's USB-C port.
3. Bare board test first: `pio run -e bench -t upload`. Relays click, sensors are simulated, nothing else may be connected.
4. Real firmware: `pio run -e trelay8 -t upload`, then `pio device monitor`.
5. Give it your Wi-Fi, in either of two ways. Both are on when no Wi-Fi is set, and come back if your Wi-Fi is unavailable for 3 minutes.
   - **Bluetooth:** open https://www.improv-wifi.com in Chrome or Edge on a phone or computer with Bluetooth, choose *Connect device to Wi-Fi*, pick `CatGenie` and enter your Wi-Fi. Home Assistant also finds it. The board tries the network first and keeps the old one if it fails. There is no password: anyone in range can do this while it is on.
   - **Setup network:** the monitor prints the password for the `CatGenie-Setup` Wi-Fi network. Join it, open http://192.168.4.1 and enter your Wi-Fi under Settings. Write the password down.
6. Open http://catgenie.local. The page has no password: anyone on your Wi-Fi can use it.

Later updates: Settings > Firmware, using `.pio/build/trelay8/firmware.bin`.

Wiring is in [docs/WIRING.md](docs/WIRING.md). Read it before connecting anything.

## What differs from the original

- After a power cut mid-cleaning, the page offers to resume. Resume drains the bowl and raises the arm, then redoes the interrupted part (Scoop 1-3, Wash 1-3, named by the `// ---- Start ... ----` lines in the program); drying carries on from the last minute. Filling always stops at the water sensor, so a redone wash cannot overfill. Without a cat sensor it waits for you; with one it resumes by itself after 3 minutes once the cat has gone. It can be turned off under Settings. The simulator has a Power cut button to try it.
- Every output is switched off at the end of a program, on any error, and at start-up. If the control code hangs, a watchdog restarts the board.
- Water is cut after 120 s and the dryer after 30 min, whatever the program says. Programs that would exceed this are refused.
- Cleaning never starts within a minute of the cat being seen. Choose the sensor under Settings > Sensors. It is **off by default**, and then nothing starts by itself: no automatic cleaning, no resuming after a power cut and no start over MQTT. Starting by hand still works, so check the bowl first.
- One stage (scoop, wash or dry) can be run alone. A lone wash ends by emptying the bowl; lone drying pumps first and adds no soap.
- The page shows timers for every stage, step and part, and warns when filling or draining is slow, or when the program stops moving. It cannot sense whether the motors really turn.
- For testing, the cat sensor can be ignored for an hour. Only manual starts work meanwhile.
- The red light on the board is solid while all is well and flashes when something needs attention: an error, the restart to confirm, a dirty water sensor, or the setup network showing.
- Wi-Fi can also be set over Bluetooth (Improv), while the setup network is showing. Bluetooth is off the rest of the time.
- Settings ends with what the board reports about itself: processor use per core, memory, firmware and file space, network details and why it last restarted. Processor use is sampled every millisecond, so it is close but not exact. A process list shows each task, busiest first, and splits the main loop into the web addresses it answers, the Wi-Fi check, Bluetooth and MQTT, so a spike shows its cause.
- The front panel is replaced by the web page, plus one optional start/stop button and buzzer.
- RS485 sync between several CatGenies is not included. Use the lock over MQTT instead.
- The clock comes from the internet (NTP: pool.ntp.org, Cloudflare, NIST). Until it is set, quiet hours are ignored.
- MQTT messages keep the original format. `CATProgram@5` is automatic, `1` to `4` select that program.
- The cat sensor is not watched during a cleaning cycle, as in the original.
- A VL53L0X distance sensor can replace the cat sensor. If it stops answering, that counts as a cat and cleaning stays blocked.
- A ready-made cat sensor module that pulls low, and a metal probe water sensor, can be used instead of the original sensors. See [docs/WIRING.md](docs/WIRING.md).

## Layout

- `lib/genie` control logic, shared by firmware, tests and simulator
- `src` board support, Wi-Fi, web server, MQTT
- `web` the page, `tasklists` the built-in programs (both compiled into the firmware)
