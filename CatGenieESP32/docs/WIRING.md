# Wiring

**Mains voltage can kill, and water is nearby.** Unplug before touching anything, use a GFCI outlet, keep the original fuse and earth connections, and have someone qualified check the mains side if you are unsure. CatGenie connectors differ between machines, so check yours against the [CatGenie 120 schematic](https://github.com/s-simma/MyCATControl/blob/master/board/CatGenie120-sch.pdf) from MyCATControl, sheet 2.

## Power

- 110 V to an enclosed, certified 5 V supply, 2 A or more, then to the board's **USB-C port**.
- The screw terminal is for 12-24 V DC. Do not put 5 V or mains there.
- Run the sensors from the same 5 V supply, with grounds joined. The header only has 3.3 V.

## Relays

| Relay | GPIO | Load |
|---|---|---|
| K1 | 33 | Scoop direction, fed by K3 |
| K2 | 32 | Bowl direction, fed by K4 |
| K3 | 13 | Scoop motor power |
| K4 | 12 | Bowl motor power |
| K5 | 21 | Dryer fan and heater, **through a separate relay or contactor rated for the heater** |
| K6 | 19 | Water valve |
| K7 | 18 | Dosage (soap) pump |
| K8 | 5 | Drain pump |

Bowl and scoop motors: the power relay's NO contact feeds the direction relay's COM. The direction relay's NC and NO contacts go to the two motor windings, with the motor capacitor between those windings. Resting position (NC) is bowl counter-clockwise and scoop **down**: on this machine K1 on raises the arm, and the firmware is set for that. If a motor turns the wrong way, swap NC and NO.

The schematic's capacitor and resistor values are for 230 V. The original author lists these parts as different for 110 V: F1, R1, R60, R61, C101, C102, C103, R100. Reuse or match the values on your own 110 V board. K8's pin goes high for a moment at power-up, so the drain pump may blip then. Never move the water valve or the dryer to K8.

## Signals (3.3 V maximum on every pin)

| Signal | GPIO | Needs |
|---|---|---|
| Water sensor | 34 | Two equal resistors (10k + 10k) halving the 0-5 V signal |
| Water sensor LED | 26 | Transistor switch to 5 V, HIGH = on, with a series resistor (200 ohm originally) |
| Cat sensor | 27 | Inverting N-MOSFET as in the original (T42). HIGH = cat seen |
| Cat sensor LED | 23 | Fast transistor switch, 34.5 kHz, series resistor (180 ohm originally) |
| Dryer fuse | 35 | Mains-rated AC optocoupler, output to GND, 10k pull-up to 3.3 V. LOW = dryer has power |
| Valve feedback | 36 | Inverting level shifter, 10k pull-up to 3.3 V. LOW = valve has power |
| Start/stop button | 4 | Optional, to GND |
| Buzzer | 22 | Optional, through a transistor |

Avoid IO2 and IO15; they affect how the board starts.

### Other sensor kinds

Settings > Sensors lets you use simpler sensors instead of the original ones. **The cat sensor is off until you choose one there.**

**VL53L0X distance sensor**, for the cat. Disconnect the infrared cat sensor and its LED first, because SDA uses the LED pin. SCL is on IO14 (it was IO22 before 2.9.1).

| Module | Board |
|---|---|
| VIN | 3V3, not 5 V |
| GND | GND |
| SDA | IO23, no resistor |
| SCL | IO14, no resistor |

- Leave XSHUT and GPIO1 open. Keep the wires short, about 30 cm.
- Mount it out of reach of splashes, with a clear view of where the cat sits.
- "Cat is closer than" must be below the reading with the machine empty and the bowl turning.
- No answer from the sensor counts as a cat. **Nothing in range counts as no cat**, and dark fur shortens the range, so test it with something as dark as your cat.

**Cat sensor pulls low**, with the infrared sensor selected. For a ready-made module (an IR obstacle sensor, for example) whose output goes low when it sees something. Connect its output straight to IO27, but only if the output stays at 3.3 V or below: power the module from 3.3 V, or put a 10k + 20k divider on its output when it runs on 5 V. IO27 then gets a pull-down, so an unplugged sensor still reads as a cat and blocks cleaning. Nothing goes on IO23.

**Metal probe water sensor.** Two metal probes at the full-water height, instead of the optical sensor:

- Probe A: IO26, through a 330 ohm resistor. The firmware powers it for about a millisecond per reading, never steadily.
- Probe B: IO34, with a 10k resistor from IO34 to GND. No divider: the probe never gets more than 3.3 V.
- Use titanium, graphite or 316 (A4) stainless. Plain steel rusts.
- Readings are low numbers on the 0-1023 scale (0.35 V is about 108). Start with dirty 60, empty 78 and full 108, then check against the live reading with the bowl dry and with water touching both probes.

With the probe setting on, water touching the probes always closes the water valve at once, in a cleaning or in test mode, and test mode will not open it while they are wet. This is a firmware guard only: a float switch in the valve's power line still protects against a stuck relay or a frozen board.

To set the levels, use Settings > Sensors: press "Probes are dry now" with the bowl dry, then "Probes are in water now" with both probes in a cup of tap water, check the levels it fills in, and save.

A probe only knows "touching water" or not, so it cannot see a dirty sensor the way the optical one does. A reading above "dirty" with a dry bowl means water is standing at the probes or something is bridging them.

## Overflow cut-off

The original board has a comparator (IC1A, T71) that cuts the water valve when the bowl is full, with no software involved. Build that circuit or use an independent float switch that breaks the valve supply. The time limit in the firmware is a backup, not a replacement: a welded relay contact ignores software.

If you leave out valve feedback or the dryer fuse sensor, turn off its check under Settings > Sensors. You lose that protection.

## First tests

1. `bench` firmware on a bare board: every relay clicks in a full cycle.
2. Real firmware, sensors connected, **no mains loads**: wave a hand at the cat sensor, then pour water to the fill level and compare the readings with Settings > Sensors.
3. One load at a time in Service mode, standing by the plug. Check motor directions and that the water cut-off works.
4. A full cycle while you watch. Only then turn on automatic mode.
