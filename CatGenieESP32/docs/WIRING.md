# Wiring

**Mains voltage can kill, and water is nearby.** Unplug before touching anything, use a GFCI outlet, keep the original fuse and earth connections, and have someone qualified check the mains side if you are unsure. CatGenie connectors differ between machines, so check yours against the schematic in `MyCATControl-master/board/CatGenie120-sch.pdf`, sheet 2.

## Power

- 110 V to an enclosed, certified 5 V supply, 2 A or more, then to the board's **USB-C port**.
- The screw terminal is for 12-24 V DC. Do not put 5 V or mains there.
- Run the sensors from the same 5 V supply, with grounds joined. The header only has 3.3 V.

## Relays

| Relay | GPIO | Load |
|---|---|---|
| K1 | 33 | Water valve |
| K2 | 32 | Dryer fan and heater, **through a separate relay or contactor rated for the heater** |
| K3 | 13 | Drain pump |
| K4 | 12 | Bowl direction |
| K5 | 21 | Bowl motor power |
| K6 | 19 | Scoop motor power |
| K7 | 18 | Dosage pump |
| K8 | 5 | Scoop direction |

Bowl and scoop motors: the power relay's NO contact feeds the direction relay's COM. The direction relay's NC and NO contacts go to the two motor windings, with the motor capacitor between those windings. Resting position (NC) must be bowl counter-clockwise and scoop up; if a motor turns the wrong way, swap NC and NO.

The schematic's capacitor and resistor values are for 230 V. The original author lists these parts as different for 110 V: F1, R1, R60, R61, C101, C102, C103, R100. Reuse or match the values on your own 110 V board. Keep K8 as a direction relay: its pin goes high for a moment at power-up.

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

## Overflow cut-off

The original board has a comparator (IC1A, T71) that cuts the water valve when the bowl is full, with no software involved. Build that circuit or use an independent float switch that breaks the valve supply. The time limit in the firmware is a backup, not a replacement: a welded relay contact ignores software.

If you leave out valve feedback or the dryer fuse sensor, turn off its check under Settings > Sensors. You lose that protection.

## First tests

1. `bench` firmware on a bare board: every relay clicks in a full cycle.
2. Real firmware, sensors connected, **no mains loads**: wave a hand at the cat sensor, then pour water to the fill level and compare the readings with Settings > Sensors.
3. One load at a time in Service mode, standing by the plug. Check motor directions and that the water cut-off works.
4. A full cycle while you watch. Only then turn on automatic mode.
