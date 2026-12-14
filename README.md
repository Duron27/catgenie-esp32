# CatGenie controller for the LILYGO T-Relay-8 (ESP32)

A port of [MyCATControl](https://github.com/s-simma/MyCATControl) by s-simma (Arduino MKR1000) with a new web page. It uses the original cleaning programs unchanged.

**Status:** in use on one CatGenie 120 with the relays connected. The sensors are not wired there yet, so treat it as a test version and stay nearby for the first cleanings.

## Try it without hardware

Linux or macOS, with `g++`, `make` and Python 3, from the `CatGenieESP32` folder (see step 1 below for getting the code):

    make test              # runs the control code against a simulated machine
    make sim SPEED=20      # the real web page at http://localhost:8080, 20 times faster

The simulator has switches for a cat in the bowl, no water, a blocked drain, a blown dryer fuse and a power cut.

## Build and install

### What you need

- A **LILYGO T-Relay-8** (ESP32 with 8 relays).
- A **LILYGO T-U2T** USB adapter, for the first install only. A plain USB-C cable only powers the board; the computer will not see it.
- A computer with Linux, macOS or Windows, with **Python 3.8 or newer** and **git**.
- Power for the board and the wiring to the CatGenie: see [the wiring guide](CatGenieESP32/docs/WIRING.md). **Read it before connecting anything to the machine.**
- For Wi-Fi setup over Bluetooth: Chrome or Edge on Android, Windows, macOS or Linux, on a device with Bluetooth. iPhone and Firefox cannot do this; use the setup network instead.

### 1. Get the code

    git clone https://github.com/Duron27/catgenie-esp32.git
    cd catgenie-esp32/CatGenieESP32

### 2. Install PlatformIO

PlatformIO builds and uploads the firmware. Either of these works:

    pipx install platformio                 # if you have pipx

    python3 -m venv ~/.pio-venv             # or in a virtual environment
    ~/.pio-venv/bin/pip install platformio
    export PATH="$HOME/.pio-venv/bin:$PATH" # add this line to ~/.bashrc to keep it

Check with `pio --version`. The PlatformIO extension for VS Code works too: open the `CatGenieESP32` folder and use its Build and Upload buttons with the `trelay8` environment.

### 3. Build

    pio run -e trelay8

The first build downloads the ESP32 tools, a few hundred MB, and takes a few minutes. The result is `.pio/build/trelay8/firmware.bin`. The web page and the built-in programs are compiled into it, so there is nothing else to upload.

### 4. Connect the board

1. **Unplug the CatGenie from the mains.** For the first install the board can be out of the machine, powered from USB alone.
2. Plug the T-U2T into the board's USB-C port, and the T-U2T into the computer.
3. Find its port with `pio device list`.
   - **Linux:** it shows as `/dev/ttyACM0` or `/dev/ttyUSB0`. If the upload says *permission denied*, run `sudo usermod -aG dialout $USER` (on Arch: `uucp`) and log out and back in. For one session only: `sudo setfacl -m u:$USER:rw /dev/ttyACM0`.
   - **Windows:** it shows as a COM port. If none appears, install the WCH CH9102 (CH343) driver.
   - **macOS:** usually works as is; otherwise install the same WCH driver.

### 5. Test the bare board (recommended)

    pio run -e bench -t upload

This version clicks the real relays but simulates every sensor, so you can watch the relay lights while a program runs. **Never connect it to the CatGenie.**

### 6. Install the real firmware

    pio run -e trelay8 -t upload
    pio device monitor          # Ctrl+C to leave

With more than one board attached, add `--upload-port /dev/ttyACM0` (or `COM5`). If the upload stops at *Connecting...*, press the board's Reset button once while it waits. The monitor shows what the board is doing, including the setup network's password.

### 7. Give it your Wi-Fi

The board only works on **2.4 GHz** Wi-Fi. A router that uses one name for both bands is fine; the board joins the 2.4 GHz part. There are two ways to set it up. Both are on when no Wi-Fi is set, and come back if your Wi-Fi is unavailable for 3 minutes.

- **Bluetooth:** open https://www.improv-wifi.com in Chrome or Edge, choose *Connect device to Wi-Fi*, pick `CatGenie` and enter your Wi-Fi. Home Assistant also finds it. The board tries the network first and keeps the old one if it fails. There is no password: anyone in range can do this while it is on.
- **Setup network:** the monitor prints the password for the `CatGenie-Setup` network. Join it, open http://192.168.4.1 and enter your Wi-Fi under Settings. Write the password down: it stays the same, and it is only printed over USB.

### 8. Set it up

Open http://catgenie.local, or the board's IP address from your router if that name does not work (some Android and Windows devices do not support `.local` names). The page has no password: anyone on your Wi-Fi can use it.

Under **Settings**, set the time zone, then the sensors: which cat sensor is fitted, and the water sensor levels, using the live reading with an empty and a full bowl. Until a cat sensor is chosen nothing starts by itself. **Test** runs each part by hand, which is the way to check the wiring and motor directions. MQTT is optional and stays off until a server is entered.

Mount the board in the machine and connect the CatGenie only after the bare board test, following [the wiring guide](CatGenieESP32/docs/WIRING.md).

### Updating

Build a new `firmware.bin` (step 3), then on the page: **Settings > Software > Choose file > Install update**. Updates are refused during a cleaning. The board switches everything off, restarts within about a minute and keeps its settings, Wi-Fi and programs. From a terminal instead:

    curl -H 'X-CatGenie: 1' -F fw=@.pio/build/trelay8/firmware.bin http://catgenie.local/api/update

USB is only needed again if the board no longer starts or cannot reach Wi-Fi.

### Troubleshooting

- **Page does not open:** check **Settings > Board** from another device, the router's list of devices, or the USB monitor for the IP address. The red light flashes while the setup network is on.
- **Forgot the setup network password:** connect USB and open the monitor; it is printed every time the setup network starts. Or use Bluetooth setup.
- **Start again from scratch:** `pio run -e trelay8 -t erase`, then install again (step 6). This deletes Wi-Fi, settings and edited programs.
- **A motor turns the wrong way:** swap NC and NO on its direction relay, as described in [the wiring guide](CatGenieESP32/docs/WIRING.md).
- **Something seems slow or stuck:** **Settings > Board** lists every process, busiest first, with what the main loop was doing.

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
- A ready-made cat sensor module that pulls low, and a metal probe water sensor, can be used instead of the original sensors. See [the wiring guide](CatGenieESP32/docs/WIRING.md).

## Layout

Everything is in the `CatGenieESP32` folder. The original MyCATControl project is not included; it is linked above.


- `CatGenieESP32/lib/genie` control logic, shared by firmware, tests and simulator
- `CatGenieESP32/src` board support, Wi-Fi, web server, MQTT
- `CatGenieESP32/web` the page, `CatGenieESP32/tasklists` the built-in programs (both compiled into the firmware)
- `CatGenieESP32/test`, `CatGenieESP32/sim` desktop tests and simulator
- `CatGenieESP32/docs/WIRING.md` how to connect the board to the machine

## Credits

The cleaning programs in `CatGenieESP32/tasklists/` and the way the control logic works come from [MyCATControl](https://github.com/s-simma/MyCATControl) by s-simma. That project has no licence, so its author has not formally given permission for this use; it will be asked for. The web page, Wi-Fi and Bluetooth setup, resuming after a power cut, the board page and the ESP32 support are new.
