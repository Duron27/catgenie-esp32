// LILYGO T-Relay-8 (ESP32). Check against docs/WIRING.md before changing anything.
#pragma once
#include "tasklist.h"

// Relay outputs, active HIGH, in the order of enum Output (not of K1-K8).
// Traced from the user's machine. GPIO5 (K8) is pulled high for a moment while
// the ESP32 boots, so the drain pump may blip at power-up; that is harmless.
// Never put the water valve or the dryer on K8.
constexpr uint8_t RELAY_PIN[OUT_COUNT] = {
  19,  // K6 water valve
  21,  // K5 dryer (fan + heater, through a contactor)
  5,   // K8 drain pump
  32,  // K2 bowl direction, fed by K4
  12,  // K4 bowl motor power
  13,  // K3 scoop motor power
  18,  // K7 dosage pump
  33,  // K1 scoop direction, fed by K3
};

constexpr uint8_t PIN_WATER_SENSOR = 34;   // analog, through a divider
constexpr uint8_t PIN_WATER_LED = 26;      // HIGH = sensor LED on, or metal probe power
constexpr uint8_t PIN_CAT_SENSOR = 27;     // HIGH = cat seen, or LOW with "Cat sensor pulls low"
constexpr uint8_t PIN_CAT_LED = 23;        // 34.5 kHz bursts, infrared sensor only
constexpr uint8_t PIN_TOF_SDA = 23;        // VL53L0X, instead of the cat LED
constexpr uint8_t PIN_TOF_SCL = 14;        // VL53L0X (moved from IO22, whose header pin broke off)
constexpr uint8_t PIN_DRYER_FUSE = 35;     // LOW = dryer has power
constexpr uint8_t PIN_VALVE_FEEDBACK = 36; // LOW = valve has power
constexpr uint8_t PIN_BUTTON = 4;          // optional, to GND
constexpr uint8_t PIN_BUZZER = 22;         // optional, HIGH = sound. Silent while the VL53L0X is selected
constexpr uint8_t PIN_STATUS_LED = 25;     // on the board, LOW = lit

// Sensor volts = pin volts * this. Two equal resistors give 2.
constexpr float WATER_DIVIDER = 2.0f;
