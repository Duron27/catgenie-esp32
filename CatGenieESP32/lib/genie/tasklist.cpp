#include "tasklist.h"
#include <cctype>
#include <cmath>
#include <cstdlib>

static std::vector<std::string> words(const std::string &line) {
  std::vector<std::string> w;
  std::string cur;
  for (char c : line) {
    if (c == ' ' || c == '\t' || c == '\r') {
      if (!cur.empty()) w.push_back(cur);
      cur.clear();
    } else cur += c;
  }
  if (!cur.empty()) w.push_back(cur);
  return w;
}

static bool tenths(const std::string &s, uint16_t &out) {
  char *end = nullptr;
  double v = strtod(s.c_str(), &end);
  if (end == s.c_str() || *end || !std::isfinite(v)) return false;
  long t = lround(v * 10);
  if (t < 1 || t > 36000) return false;   // 0.1 s .. 1 hour
  out = (uint16_t)t;
  return true;
}

struct Cmd { const char *a, *b; Op op; };
static const Cmd CMDS[] = {
  {"bowl", "stop", Op::BowlStop}, {"bowl", "ccw", Op::BowlCcw}, {"bowl", "cw", Op::BowlCw},
  {"scopper", "stop", Op::ScoopStop}, {"scopper", "up", Op::ScoopUp}, {"scopper", "down", Op::ScoopDown},
  {"drainpump", "stop", Op::DrainOff}, {"drainpump", "on", Op::DrainOn},
  {"dospump", "stop", Op::DoseOff}, {"dospump", "on", Op::DoseOn},
  {"dryer", "stop", Op::DryerOff}, {"dryer", "on", Op::DryerOn},
  {"water", "stop", Op::WaterOff}, {"water", "on", Op::WaterOn},
};

static bool decode(const std::vector<std::string> &w, Task &t) {
  t.arg = 0;
  if (w[0] == "wait" && w.size() == 2) { t.op = Op::Wait; return tenths(w[1], t.arg); }
  if (w[0] == "water" && w.size() == 3) {
    if (w[1] == "waitin") { t.op = Op::WaitCovered; return tenths(w[2], t.arg); }
    if (w[1] == "waitout") { t.op = Op::WaitFree; return tenths(w[2], t.arg); }
    if (w[1] == "is" && w[2] == "on") { t.op = Op::CheckWaterOn; return true; }
    if (w[1] == "is" && w[2] == "stop") { t.op = Op::CheckWaterOff; return true; }
    return false;
  }
  if (w.size() != 2) return false;
  for (auto &c : CMDS)
    if (w[0] == c.a && w[1] == c.b) { t.op = c.op; return true; }
  return false;
}

static bool isWait(Op op) { return op == Op::Wait || op == Op::WaitCovered || op == Op::WaitFree; }

uint32_t Tasklist::seconds() const {
  uint32_t t = 0;
  for (auto &k : tasks) if (isWait(k.op)) t += k.arg;
  return t / 10;
}

// Reject programs that would hold the water valve or heater on for too long.
std::string checkLimits(const std::vector<Task> &tasks) {
  bool water = false, dryer = false;
  uint32_t waterT = 0, dryerT = 0;
  for (auto &k : tasks) {
    if (k.op == Op::WaterOn && !water) { water = true; waterT = 0; }
    if (k.op == Op::WaterOff) water = false;
    if (k.op == Op::DryerOn && !dryer) { dryer = true; dryerT = 0; }
    if (k.op == Op::DryerOff) dryer = false;
    if (water && dryer) return "water and dryer are on at the same time";
    if (isWait(k.op)) {
      if (water) waterT += k.arg;
      if (dryer) dryerT += k.arg;
    }
    if (waterT >= MAX_WATER_S * 10) return "water could stay on for 120 seconds or more";
    if (dryerT >= MAX_DRYER_S * 10) return "dryer could stay on for 30 minutes or more";
  }
  if (water) return "water is never stopped";
  if (dryer) return "dryer is never stopped";
  return "";
}

Tasklist parseTasklist(const std::string &text) {
  Tasklist out;
  bool header = false, ended = false;
  int lineNo = 0;
  size_t pos = 0;
  auto fail = [&](const std::string &why) {
    out.error = "Line " + std::to_string(lineNo) + ": " + why;
    out.tasks.clear();
    return out;
  };
  while (pos < text.size() && !ended) {
    size_t nl = text.find('\n', pos);
    if (nl == std::string::npos) nl = text.size();
    auto line = text.substr(pos, nl - pos);
    pos = nl + 1;
    lineNo++;
    auto w = words(line);
    // "// ---- Start scop 2 ----" names the part that follows.
    if (out.id && w.size() >= 5 && w[0] == "//" && w[1] == "----" && w[2] == "Start" && w.back() == "----") {
      std::string name;
      for (size_t i = 3; i + 1 < w.size(); i++) name += (name.empty() ? "" : " ") + w[i];
      if (name.compare(0, 4, "scop") == 0 && name.compare(0, 5, "scoop") != 0) name = "scoop" + name.substr(4);
      if (name == "Dry") name = "drying";
      name[0] = toupper((unsigned char)name[0]);
      if (!out.sections.empty() && out.sections.back().at == out.tasks.size()) out.sections.back().name = name;
      else out.sections.push_back({out.tasks.size(), name});
      continue;
    }
    if (w.empty() || w[0].compare(0, 2, "//") == 0) continue;
    if (!header) {
      if (w[0] != "<CATGenie>") return fail("file must begin with <CATGenie>");
      header = true;
      continue;
    }
    if (w[0] == "tasklist") {
      if (w.size() == 3 && w[1] == "start" && !out.id) {
        out.id = atoi(w[2].c_str());
        if (out.id < 1 || out.id > TASKLISTS) return fail("tasklist number must be 1 to 5");
        continue;
      }
      if (w.size() == 2 && w[1] == "end" && out.id) { ended = true; continue; }
      return fail("misplaced tasklist line");
    }
    if (!out.id) return fail("expected 'tasklist start <number>'");
    Task t;
    if (!decode(w, t)) return fail("not understood: " + line.substr(0, 40));
    if ((int)out.tasks.size() >= MAX_TASKS) return fail("more than 390 commands");
    out.tasks.push_back(t);
  }
  if (!ended) return fail("missing 'tasklist end'");
  if (out.tasks.empty()) return fail("no commands");
  // Without markers, or before the first one, the stages serve as sections.
  if (out.sections.empty()) {
    size_t wash = out.tasks.size(), dry = dryStart(out);
    for (size_t i = 0; i < out.tasks.size(); i++) if (out.tasks[i].op == Op::WaterOn) { wash = i; break; }
    if (wash > dry) wash = dry;
    if (wash > 0) out.sections.push_back({0, "Scooping"});
    if (wash < dry) out.sections.push_back({wash, "Washing"});
    if (dry < out.tasks.size()) out.sections.push_back({dry, "Drying"});
  } else if (out.sections[0].at > 0) out.sections.insert(out.sections.begin(), {0, "Start"});
  while (!out.sections.empty() && out.sections.back().at >= out.tasks.size()) out.sections.pop_back();
  auto why = checkLimits(out.tasks);
  if (!why.empty()) { out.error = "Unsafe program: " + why; out.tasks.clear(); }
  return out;
}

size_t dryStart(const Tasklist &p) {
  const size_t n = p.tasks.size();
  size_t lastWater = 0;
  for (size_t i = 0; i < n; i++) if (p.tasks[i].op == Op::WaterOn) lastWater = i;
  for (size_t i = lastWater; i < n; i++) if (p.tasks[i].op == Op::DryerOn) return i;
  return n;
}

Tasklist cutStage(const Tasklist &full, int stage) {
  Tasklist out;
  out.id = full.id;
  auto &all = full.tasks;
  const size_t n = all.size();
  size_t wash = n, dry = dryStart(full);
  for (size_t i = 0; i < n; i++)
    if (all[i].op == Op::WaterOn) { wash = i; break; }
  if (wash == n) wash = dry;
  size_t from = stage == 1 ? 0 : stage == 2 ? wash : dry, to = stage == 1 ? wash : stage == 2 ? dry : n;
  if (stage < 1 || stage > 3 || from >= to) { out.error = "this program has no such stage"; return out; }

  // Keep the bowl turning the way it was when the stage begins.
  Op bowl = Op::BowlStop;
  for (size_t i = 0; i < from; i++)
    if (all[i].op == Op::BowlStop || all[i].op == Op::BowlCcw || all[i].op == Op::BowlCw) bowl = all[i].op;
  if (from) out.tasks.push_back({bowl, 0});

  const Task drained[] = {{Op::DrainOn, 0}, {Op::Wait, 650}, {Op::WaitFree, 10}, {Op::DrainOff, 0}};
  // Never heat a bowl that still holds water.
  if (stage == 3) out.tasks.insert(out.tasks.end(), drained, drained + 4);
  for (size_t i = from; i < to; i++) {
    // Extra drying follows a normal cleaning, which has already added its soap.
    if (stage == 3 && all[i].op == Op::DoseOn) continue;
    out.tasks.push_back(all[i]);
  }
  // The full program is still pumping when the dryer starts, so finish that here.
  if (stage == 2) out.tasks.insert(out.tasks.end(), drained, drained + 4);
  out.error = checkLimits(out.tasks);
  if (!out.error.empty()) out.tasks.clear();
  return out;
}
