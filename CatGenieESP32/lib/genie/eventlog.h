// The board's log: errors, when they cleared, and ordinary events, kept through restarts.
// Written to be shared between board projects: each board numbers its own codes, and
// its page turns them into words.
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <string>

struct LogEntry {
  int64_t t = 0;            // seconds since 1970; 0 = the clock was not set when it happened
  uint32_t up = 0;          // seconds since that start-up
  char kind = 'i';          // 'e' error, 'c' error cleared, 'i' event
  int code = 0;
  std::string detail;       // a few words or a number, at most MAX_DETAIL characters
  bool thisBoot = false;    // happened since this start-up (not saved)
};

class EventLog {
public:
  // Hard limits, so the log can never fill the memory or the storage: at most 100 entries of
  // under 80 bytes, about 8 KB, kept the same size forever. Errors and events are counted
  // apart, so a busy day of events never pushes an error out.
  static constexpr int MAX_ERRORS = 40, MAX_EVENTS = 60, MAX_DETAIL = 40, MAX_FILE = 16384;
  std::deque<LogEntry> items;                              // oldest first
  uint32_t changes = 0;
  std::function<void(const LogEntry &)> onAdd;             // e.g. to print it over USB

  void load(const std::string &text);
  std::string text() const;                                // what is saved
  void add(int64_t t, uint32_t up, char kind, int code, const std::string &detail = "");
  // The clock has just been set: date what happened since this start-up. True if anything changed.
  bool clockSet(int64_t t, uint32_t up);
  void clear();
  // {"now":..,"up":..,"e":[{"t":..,"u":..,"k":"e","c":3,"d":"..","b":1}, ...]}, newest first
  std::string json(int64_t now, uint32_t up) const;

private:
  void trim(bool events);
};
