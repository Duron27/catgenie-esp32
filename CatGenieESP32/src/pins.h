// LILYGO T-Relay-8 (ESP32). Check against docs/WIRING.md before changing anything.
#pragma once
#include "tasklist.h"

// Relay outputs, active HIGH, in the order of enum Output.
// GPIO5 (K8) is pulled high while the ESP32 boots, so it only gets a direction
// relay, which does nothing until the matching motor relay closes.
constexpr uint8_t RELAY_PIN[OUT_COUNT] = {
  33,  // K1 water valve
  32,  // K2 dryer (fan + heater, through a contactor)
  13,  // K3 drain pump
  12,  // K4 bowl direction
  21,  // K5 bowl motor
  19,  // K6 scoop motor
  18,  // K7 dosage pump
  5,   // K8 scoop direction
};

constexpr uint8_t PIN_WATER_SENSOR = 34;   // analog, through a divider
constexpr uint8_t PIN_WATER_LED = 26;      // HIGH = sensor LED on
constexpr uint8_t PIN_CAT_SENSOR = 27;     // HIGH = cat seen (inverted by the level shifter)
constexpr uint8_t PIN_CAT_LED = 23;        // 34.5 kHz bursts
constexpr uint8_t PIN_DRYER_FUSE = 35;     // LOW = dryer has power
constexpr uint8_t PIN_VALVE_FEEDBACK = 36; // LOW = valve has power
constexpr uint8_t PIN_BUTTON = 4;          // optional, to GND
constexpr uint8_t PIN_BUZZER = 22;         // optional, HIGH = sound
constexpr uint8_t PIN_STATUS_LED = 25;     // on the board, LOW = lit

// Sensor volts = pin volts * this. Two equal resistors give 2.
constexpr float WATER_DIVIDER = 2.0f;
