// Parser for the original MyCATControl tasklist format (Full_1.txt etc.).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

enum Output : uint8_t {
  OUT_WATER, OUT_DRYER, OUT_DRAIN, OUT_BOWL_DIR, OUT_BOWL, OUT_SCOOP, OUT_DOSE, OUT_SCOOP_DIR,
  OUT_COUNT
};

enum class Op : uint8_t {
  Wait,                             // arg = tenths of a second
  BowlStop, BowlCcw, BowlCw,
  ScoopStop, ScoopUp, ScoopDown,
  DrainOff, DrainOn, DoseOff, DoseOn, DryerOff, DryerOn, WaterOff, WaterOn,
  WaitCovered, WaitFree,            // arg = timeout, tenths of a second
  CheckWaterOn, CheckWaterOff
};

struct Task { Op op; uint16_t arg; };

// A named part of a program, from a "// ---- Start wash 2 ----" comment.
struct Section { size_t at; std::string name; };

struct Tasklist {
  int id = 0;                       // number on the "tasklist start" line
  std::vector<Task> tasks;
  std::vector<Section> sections;    // in order; the first starts at 0
  std::string error;                // empty when valid
  uint32_t seconds() const;         // worst-case run time
};

// Absolute limits, enforced both when a tasklist is uploaded and while running.
constexpr uint32_t MAX_WATER_S = 120;
constexpr uint32_t MAX_DRYER_S = 30 * 60;
constexpr int MAX_TASKS = 390;
constexpr int TASKLISTS = 5;

Tasklist parseTasklist(const std::string &text);
std::string checkLimits(const std::vector<Task> &tasks);   // "" or why the program is unsafe
size_t dryStart(const Tasklist &p);                        // first drying step, or the end

// One stage of a program, safe to run alone: 1 scoop, 2 wash, 3 dry.
Tasklist cutStage(const Tasklist &full, int stage);
