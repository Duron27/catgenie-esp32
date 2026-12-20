// The cat's visits: when it went in, how long it stayed, and how close it came.
// Kept apart from the event log, so a busy day of visits never pushes out errors or cleanings.
#pragma once
#include <cstdint>
#include <deque>
#include <string>

struct Visit {
  int64_t t = 0;            // when it went in, seconds since 1970; 0 = the clock was not set
  uint32_t up = 0;          // when it went in, seconds since that start-up
  uint32_t secs = 0;        // how long it stayed
  int mm = -1;              // closest VL53L0X reading, -1 = not measured (pin sensor)
  bool cleaning = false;    // a cleaning ran during the visit
  bool thisBoot = false;    // happened since this start-up (not saved)
};

class VisitLog {
public:
  // At most 500 visits of under 32 bytes, about 16 KB in storage, the same size forever.
  static constexpr int MAX = 500, MAX_FILE = 24576;
  std::deque<Visit> items;                                 // oldest first
  uint32_t changes = 0;

  void load(const std::string &text);
  std::string text() const;                                // what is saved
  void add(const Visit &v);
  // The clock has just been set: date the visits since this start-up. True if anything changed.
  bool clockSet(int64_t t, uint32_t up);
  void clear();
  // {"now":..,"up":..,"v":[[t,up,secs,mm,cleaning,thisBoot], ...]}, newest first
  std::string json(int64_t now, uint32_t up) const;
};
