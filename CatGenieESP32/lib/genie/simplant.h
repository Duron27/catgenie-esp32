// Crude model of a CatGenie: lets the program run with no machine attached.
#pragma once
#include "tasklist.h"
struct SimPlant {
  bool out[OUT_COUNT] = {};
  double level = 0;                 // 0 empty .. 1 full
  bool noWater = false, drainBlocked = false, fuseBlown = false;
  void step(double s) {
    if (valveOn()) level += s / 45;
    if (out[OUT_DRAIN] && !drainBlocked) level -= s / 20;
    if (level < 0) level = 0;
    if (level > 1.1) level = 1.1;
  }
  bool full() const { return level >= 1; }
  // Like the original board: a full bowl cuts the valve regardless of software.
  bool valveOn() const { return out[OUT_WATER] && !noWater && !full(); }
  int sensor() const { return full() ? 900 : level > 0.6 ? 620 : 70; }
};
