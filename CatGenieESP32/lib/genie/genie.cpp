#include "genie.h"
#include <cstdio>
#include <cstdlib>

static const char *OUT_NAMES[OUT_COUNT] = {
  "water", "dryer", "drain", "bowlDir", "bowl", "scoop", "dose", "scoopDir"};

// ---------------------------------------------------------------- helpers

Params parseForm(const std::string &body) {
  Params p;
  std::string key, cur;
  bool inVal = false;
  auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; };
  for (size_t i = 0; i <= body.size(); i++) {
    char c = i < body.size() ? body[i] : '&';
    if (c == '&') {
      if (inVal) p[key] = cur;
      key.clear(); cur.clear(); inVal = false;
    } else if (c == '=' && !inVal) { key = cur; cur.clear(); inVal = true; }
    else if (c == '+') cur += ' ';
    else if (c == '%' && i + 2 < body.size() && hex(body[i + 1]) >= 0 && hex(body[i + 2]) >= 0) {
      cur += (char)(hex(body[i + 1]) * 16 + hex(body[i + 2]));
      i += 2;
    } else cur += c;
  }
  return p;
}

std::string jsonStr(const std::string &s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
    else if (c == '\n') o += "\\n";
    else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
    else o += (char)c;
  }
  return o + "\"";
}

// ---------------------------------------------------------------- settings

struct Field { const char *name; int Config::*v; int lo, hi; };
static const Field FIELDS[] = {
  {"catTask", &Config::catTask, 1, TASKLISTS}, {"powerTask", &Config::powerTask, 0, TASKLISTS},
  {"catSeconds", &Config::catSeconds, 0, 60}, {"delayMin", &Config::delayMin, 1, 240},
  {"forceHours", &Config::forceHours, 0, 168},
  {"quiet1From", &Config::quiet1From, 0, 1439}, {"quiet1To", &Config::quiet1To, 0, 1439},
  {"quiet2From", &Config::quiet2From, 0, 1439}, {"quiet2To", &Config::quiet2To, 0, 1439},
  {"sensService", &Config::sensService, 1, 1023}, {"sensFree", &Config::sensFree, 1, 1023},
  {"sensFull", &Config::sensFull, 1, 1023},
  {"catKind", &Config::catKind, CAT_NONE, CAT_TOF}, {"catMm", &Config::catMm, 30, 1000},
};

std::string Config::set(const Params &p) {
  Config n = *this;
  for (auto &f : FIELDS) {
    auto it = p.find(f.name);
    if (it == p.end()) continue;
    char *end;
    long v = strtol(it->second.c_str(), &end, 10);
    if (it->second.empty() || *end || v < f.lo || v > f.hi)
      return std::string(f.name) + " must be between " + std::to_string(f.lo) + " and " + std::to_string(f.hi);
    n.*f.v = (int)v;
  }
  if (p.count("valveCheck")) n.valveCheck = p.at("valveCheck") == "1";
  if (p.count("fuseCheck")) n.fuseCheck = p.at("fuseCheck") == "1";
  if (p.count("catLow")) n.catLow = p.at("catLow") == "1";
  if (p.count("probe")) n.probe = p.at("probe") == "1";
  if (p.count("resume")) n.resume = p.at("resume") == "1";
  if (!(n.sensService < n.sensFree && n.sensFree < n.sensFull))
    return "Water sensor levels must rise: dirty, empty, full";
  *this = n;
  return "";
}

std::string Config::text() const {
  std::string s;
  for (auto &f : FIELDS) s += std::string(f.name) + "=" + std::to_string(this->*f.v) + "&";
  return s + "valveCheck=" + (valveCheck ? "1" : "0") + "&fuseCheck=" + (fuseCheck ? "1" : "0") +
         "&catLow=" + (catLow ? "1" : "0") + "&probe=" + (probe ? "1" : "0") + "&resume=" + (resume ? "1" : "0");
}

std::string Config::json() const {
  std::string s = "{";
  for (auto &f : FIELDS) s += jsonStr(f.name) + ":" + std::to_string(this->*f.v) + ",";
  auto b = [](bool v) { return v ? "true" : "false"; };
  return s + "\"valveCheck\":" + b(valveCheck) + ",\"fuseCheck\":" + b(fuseCheck) +
         ",\"catLow\":" + b(catLow) + ",\"probe\":" + b(probe) + ",\"resume\":" + b(resume) + "}";
}

// ---------------------------------------------------------------- outputs

void Genie::set(Output o, bool on, uint32_t maxS) {
  if (on && !out[o]) outSince[o] = now;
  if (on) outMax[o] = maxS;
  if (o == OUT_DRYER && on != out[o]) dryerS = 0;
  out[o] = on;
  hal.setOutput(o, on);
}

// Always remove power before the direction relay moves, and let the contacts settle.
void Genie::motor(Output power, Output dir, int direction, uint32_t maxS) {
  set(power, false);
  if (direction) hal.pauseMs(20);
  // On this machine K1 is wired the other way: its relay on raises the arm.
  set(dir, direction == (dir == OUT_SCOOP_DIR ? 1 : 2));
  if (direction) { hal.pauseMs(20); set(power, true, maxS); }
}

void Genie::everythingOff() {
  // Direction relays last, so no motor is ever switched under power.
  for (Output o : {OUT_WATER, OUT_DRYER, OUT_DOSE, OUT_DRAIN, OUT_BOWL, OUT_SCOOP, OUT_BOWL_DIR, OUT_SCOOP_DIR})
    set(o, false);
}

// ---------------------------------------------------------------- start up

void Genie::begin(uint32_t nowMs) {
  now = last100 = last1s = nowMs;
  everythingOff();
  auto c = hal.load("config");
  if (!c.empty()) cfg.set(parseForm(c));
  hal.sensorSetup(cfg.catKind, cfg.catLow, cfg.probe);
  savedState = atoi(hal.load("state").c_str());
  if (savedState < 0 || savedState > 3) savedState = 0;
  // A cleaning that was cut short by a power cut left its place behind.
  auto r = parseForm(hal.load("resume"));
  if (!r.empty()) {
    resumeSaved = true;
    intr.slot = atoi(r["slot"].c_str()); intr.at = atoi(r["at"].c_str()); intr.stage = atoi(r["stage"].c_str());
    Tasklist p;
    if (intr.slot >= 1 && intr.slot <= TASKLISTS) p = parseTasklist(tasklistText(intr.slot));
    static const char *STAGES[] = {"", "Scooping", "Washing", "Drying"};
    if (p.tasks.empty() || intr.at < 0 || intr.at >= (int)p.tasks.size() || intr.stage < 0 || intr.stage > 3) dropResume();
    else if (intr.stage) intr.name = STAGES[intr.stage];
    else if ((size_t)intr.at >= dryStart(p)) intr.name = "Drying";
    else for (auto &s : p.sections) if ((int)s.at <= intr.at) intr.name = s.name;
  }
  log.load(hal.load("log"));
  visits.load(hal.load("visits"));
  startMs = nowMs;
  err = ERR_POWER_UP;
  changed();
}

void Genie::note(char kind, int code, const std::string &detail) {
  log.add(hal.epoch(), (now - startMs) / 1000, kind, code, detail);
  hal.save("log", log.text());                   // a failed write only loses the log, nothing else
}

std::string Genie::logJson() { return log.json(hal.epoch(), (now - startMs) / 1000); }
void Genie::clearLog() { log.clear(); hal.save("log", ""); }
std::string Genie::visitsJson() { return visits.json(hal.epoch(), (now - startMs) / 1000); }
void Genie::clearVisits() { visits.clear(); hal.save("visits", ""); }

// The cat has been gone long enough: write the visit down, unless it was too short to be real.
void Genie::endVisit() {
  visitOn = false;
  changed();
  uint32_t secs = (visitSeen - visitFrom) / 1000;
  if (secs < VISIT_MIN_S) return;
  Visit v;
  int64_t e = hal.epoch();
  v.t = e ? e - (now - visitFrom) / 1000 : 0;
  v.up = (visitFrom - startMs) / 1000;
  v.secs = secs;
  v.mm = visitMm;
  v.cleaning = visitClean;
  visits.add(v);
  hal.save("visits", visits.text());             // a failed write only loses the visits, nothing else
}

// Once a second: errors and cleanings that start or end are written down, and the clock dates the log.
void Genie::watchLog() {
  if (err != logErr) {
    if (logErr) note('c', logErr);
    if (err) note('e', err);
    logErr = err;
  }
  if (cleaning() != logCleaning) {
    logCleaning = cleaning();
    if (logCleaning) { cleanFrom = now; note('i', LOG_CLEAN_START, stage ? "stage " + std::to_string(stage) : std::to_string(running)); }
    else note('i', LOG_CLEAN_END, std::to_string((now - cleanFrom + 30000) / 60000));
  }
  if (!clockKnown && hal.epoch()) {
    clockKnown = true;
    if (log.clockSet(hal.epoch(), (now - startMs) / 1000)) hal.save("log", log.text());
    if (visits.clockSet(hal.epoch(), (now - startMs) / 1000)) hal.save("visits", visits.text());
  }
}

// Called before each step: the start of a section, and every minute while drying, is written down.
void Genie::checkpoint() {
  if (ptr >= origin.size() || origin[ptr] < 0) return;
  int o = origin[ptr];
  bool start = false;
  for (auto &s : secs) if ((int)s.at == o) start = true;
  if (start || ((size_t)o >= dryAt && now - savedT >= 60000)) saveResume(running, o, 0);
}

void Genie::saveResume(int slot, int at, int stage) {
  if (at == savedAt && !stage) return;
  savedAt = at;
  savedT = now;
  resumeSaved = hal.save("resume", "slot=" + std::to_string(slot) + "&at=" + std::to_string(at) + "&stage=" + std::to_string(stage));
}

void Genie::dropResume() {
  if (resumeSaved) hal.save("resume", "");
  resumeSaved = false;
  if (intr.slot) changed();
  intr = Interrupted();
}

void Genie::rememberState() {
  if (state == savedState) return;
  savedState = state;
  hal.save("state", std::to_string(state));
}

// ---------------------------------------------------------------- timing

void Genie::tick(uint32_t nowMs) {
  now = nowMs;
  trackCat();
  // Runs missed ticks too, so a slow moment does not stretch the cleaning program.
  // After a long stall only the recent ones are caught up.
  if (now - last100 > 2000) last100 = now - 100;
  while (now - last100 >= 100) { last100 += 100; tick100(); }
  if (now - last1s > 5000) last1s = now - 1000;
  while (now - last1s >= 1000) { last1s += 1000; tick1s(); }
}

void Genie::trackCat() {
  bool seen = false, fault = false;
  if (cfg.catKind == CAT_PIN) seen = hal.catSeen() != cfg.catLow;
  else if (cfg.catKind == CAT_TOF) {
    catDist = hal.catDistance();
    fault = catDist < 0;                           // a silent sensor counts as a cat
    seen = fault || catDist < cfg.catMm;
  }
  if (seen != catNow) { catNow = seen; catEdge = now; }
  // Visits are recorded whatever else is going on. A silent sensor is not a visit.
  if (seen && !fault && now - catEdge >= 20) {
    if (!visitOn) { visitOn = true; visitFrom = now; visitMm = -1; visitClean = false; changed(); }
    visitSeen = now;
    if (cfg.catKind == CAT_TOF && (visitMm < 0 || catDist < visitMm)) visitMm = catDist;
  }
  if (visitOn && state) visitClean = true;
  if (visitOn && now - visitSeen >= VISIT_GAP_MS) endVisit();
  if (catIn && now - catLast > 60000) { catIn = false; changed(); }
  if (!seen || now - catEdge < 20) return;       // 20 ms debounce
  catLast = now;
  catEver = true;
  if (fault) {                                     // blocks cleaning, but is not a visit to clean up after
    if (startIn) startIn = cfg.delayMin * 60;
    return;
  }
  bool first = !catIn;
  if (first) { catIn = true; catSince = now; }
  if (first) changed();
  if (!autoMode || state || service) return;
  // The wait restarts for as long as the cat is around.
  if (startIn || now - catSince >= (uint32_t)cfg.catSeconds * 1000) {
    if (!startIn) changed();
    startIn = cfg.delayMin * 60;
  }
}

void Genie::tick100() {
  // Hard limits. These apply to cleaning and service mode alike.
  if (out[OUT_WATER] && now - outSince[OUT_WATER] >= MAX_WATER_S * 1000) return setError(ERR_LIMIT);
  if (out[OUT_DRYER] && now - outSince[OUT_DRYER] >= MAX_DRYER_S * 1000) return setError(ERR_LIMIT);
  for (int i = 0; i < OUT_COUNT; i++)
    if (out[i] && outMax[i] && now - outSince[i] >= outMax[i] * 1000) {
      if (i == OUT_BOWL) motor(OUT_BOWL, OUT_BOWL_DIR, 0);
      else if (i == OUT_SCOOP) motor(OUT_SCOOP, OUT_SCOOP_DIR, 0);
      else set((Output)i, false);
    }

  // Read every 100 ms while cleaning or while the water runs.
  if (state || out[OUT_WATER]) water = hal.waterSensor();
  // Overfill guard: water at the metal probes always closes the valve, in a cleaning or in test mode.
  if (out[OUT_WATER] && cfg.probe && water > cfg.sensFull) {
    set(OUT_WATER, false);
    changed();
    if (waitWater != 1) note('i', LOG_WATER_CUT, state ? "cleaning" : "test mode");   // not the normal end of a fill
  }

  if (!state) return;
  phaseT[state]++;
  stepT++;
  if (limitT && ++ranT >= limitT) { stageDone(); raiseArm(); return; }
  if (out[OUT_WATER]) drainT = 0; else if (out[OUT_DRAIN]) drainT++;
  if (waitT > 0) waitT--;
  if (waitWater == 1 && (water > cfg.sensFull || (cfg.valveCheck && !hal.waterValveOn()))) waitWater = waitT = 0;
  else if (waitWater == 2 && water < cfg.sensFree) waitWater = waitT = 0;
  else if (waitWater && !waitT) return finish(waitWater == 1 ? ERR_FILL : ERR_DRAIN);

  while (state && !waitT && !waitWater) {
    if (++ptr >= prog.tasks.size()) return stage ? stageDone() : finish(0);
    checkpoint();
    exec(prog.tasks[ptr]);
  }
}

void Genie::tick1s() {
  watchLog();
  // Dryer fuse, after the dryer has had a moment to start.
  if (out[OUT_DRYER]) {
    if (++dryerS >= 2 && cfg.fuseCheck && !hal.dryerOk()) return setError(ERR_DRYER_FUSE);
  }
  if (ignoreS && !--ignoreS) changed();
  if (locked && ++lockedS > 3600) setLocked(false);
  if (state || service) { dirtyS = 0; return; }

  water = hal.waterSensor();
  idleS++;

  if (err == ERR_POWER_UP && ++upS >= 180 && cfg.resume && intr.slot) {
    // With a cat sensor it carries on by itself once the cat has gone. Without one it waits for a person.
    if (cfg.catKind && (ignoreS || catRecent() || quietTime() || locked)) return;
    autoMode = cfg.catKind != CAT_NONE;
    err = 0;
    idleS = 0;
    changed();
    if (cfg.catKind && !resumeRun(false).empty()) dropResume();
    return;
  }
  if (err == ERR_POWER_UP && upS >= 180) {
    // Nobody confirmed the restart: go back to automatic, resuming an interrupted wash.
    int resume = savedState >= 2 ? cfg.powerTask : savedState == 1 ? cfg.catTask : 0;
    if (!cfg.catKind) resume = 0;                  // nobody knows where the cat is
    if (resume && cfg.powerTask && (ignoreS || catRecent() || quietTime())) return;      // wait until the cat has gone
    autoMode = cfg.catKind != CAT_NONE;
    err = 0;
    idleS = 0;
    changed();
    if (resume && cfg.powerTask) launch(resume); else rememberState();
    return;
  }
  if (err == ERR_POWER_UP) return;

  // A dry bowl should read low; a raised value means the sensor needs cleaning.
  if (water > cfg.sensService) {
    if (++dirtyS == 20 * 60) setError(ERR_SENSOR_DIRTY);
  } else {
    dirtyS = 0;
    if (err == ERR_SENSOR_DIRTY) clearError();
  }
  if (!autoMode || err > ERR_SENSOR_DIRTY) return;

  if (cfg.forceHours && !startIn && !pending && idleS >= cfg.forceHours * 3600) { startIn = 60; changed(); }
  if (startIn && --startIn == 0) pending = true;
  // Nothing starts by itself while the cat sensor is being ignored.
  if (pending && cfg.catKind && !ignoreS && !locked && !quietTime() && !catRecent()) { pending = false; launch(cfg.catTask); }
}

bool Genie::quietTime() {
  int t = hal.minuteOfDay();
  if (t < 0) return false;
  auto in = [t](int a, int b) { return a != b && (a < b ? t >= a && t < b : t >= a || t < b); };
  return in(cfg.quiet1From, cfg.quiet1To) || in(cfg.quiet2From, cfg.quiet2To);
}

// ---------------------------------------------------------------- cleaning program

void Genie::exec(const Task &t) {
  if (t.arg) { stepT = 0; stepMax = t.arg; }
  switch (t.op) {
    case Op::Wait: waitT = t.arg; break;
    case Op::BowlStop: motor(OUT_BOWL, OUT_BOWL_DIR, 0); break;
    case Op::BowlCcw: motor(OUT_BOWL, OUT_BOWL_DIR, 1); break;
    case Op::BowlCw: motor(OUT_BOWL, OUT_BOWL_DIR, 2); break;
    case Op::ScoopStop: motor(OUT_SCOOP, OUT_SCOOP_DIR, 0); break;
    case Op::ScoopUp: motor(OUT_SCOOP, OUT_SCOOP_DIR, 1); break;
    case Op::ScoopDown: motor(OUT_SCOOP, OUT_SCOOP_DIR, 2); break;
    case Op::DrainOff: set(OUT_DRAIN, false); break;
    case Op::DrainOn: set(OUT_DRAIN, true); break;
    case Op::DoseOff: set(OUT_DOSE, false); break;
    case Op::DoseOn: set(OUT_DOSE, true); break;
    case Op::DryerOff: set(OUT_DRYER, false); break;
    case Op::DryerOn: set(OUT_DRYER, true); state = 3; rememberState(); changed(); break;
    case Op::WaterOff: set(OUT_WATER, false); break;
    case Op::WaterOn: set(OUT_WATER, true); state = 2; rememberState(); changed(); break;
    case Op::WaitCovered: waitWater = 1; waitT = t.arg; break;
    case Op::WaitFree: waitWater = 2; waitT = t.arg; break;
    case Op::CheckWaterOn: if (cfg.valveCheck && !hal.waterValveOn()) finish(ERR_FILL); break;
    case Op::CheckWaterOff: if (cfg.valveCheck && hal.waterValveOn()) finish(ERR_FILL); break;
  }
}

std::string Genie::launch(int slot) {
  auto p = parseTasklist(tasklistText(slot));
  if (!p.error.empty()) { setError(ERR_TASK_INVALID); return "Tasklist " + std::to_string(slot) + ": " + p.error; }
  origin.resize(p.tasks.size());
  for (size_t i = 0; i < origin.size(); i++) origin[i] = (int)i;
  secs = p.sections;
  dryAt = dryStart(p);
  run(p, slot, 1);
  return "";
}

void Genie::run(const Tasklist &p, int slot, int firstState) {
  everythingOff();
  prog = p;
  running = slot;
  stage = 0;
  ranT = limitT = 0;
  ptr = 0;
  waitT = waitWater = 0;
  stepT = stepMax = drainT = 0;
  for (auto &p : phaseT) p = 0;
  state = firstState;
  startIn = 0;
  pending = catIn = false;
  err = 0;
  intr = Interrupted();                            // this cleaning takes over from an interrupted one
  savedAt = -2;
  savedT = now;
  rememberState();
  changed();
  checkpoint();
  exec(prog.tasks[0]);
}

// A single stage does not count as a cleaning, so one that was due still happens.
void Genie::stageDone() {
  int idle = idleBefore + (phaseT[1] + phaseT[2] + phaseT[3]) / 10;
  bool due = cleanAfter && autoMode;
  finish(0);
  idleS = idle;
  if (due) startIn = cfg.delayMin * 60;
  changed();
}

void Genie::finish(int e) {
  everythingOff();
  state = waitT = waitWater = 0;
  running = stage = 0;
  startIn = 0;
  pending = catIn = false;
  idleS = 0;
  origin.clear();
  dropResume();                                    // it ended, so there is nothing to resume
  rememberState();
  changed();
  if (e) setError(e);
}

int Genie::remaining() const {
  if (!state) return 0;
  uint32_t t = waitWater ? 0 : waitT;
  for (size_t i = ptr + 1; i < prog.tasks.size(); i++)
    if (prog.tasks[i].op == Op::Wait) t += prog.tasks[i].arg;
  if (limitT && t > limitT - ranT) t = limitT - ranT;
  return (int)(t / 10);
}

// ---------------------------------------------------------------- commands

std::string Genie::notReady() const {
  if (service) return "Leave service mode first";
  if (state) return "Already cleaning";
  if (err == ERR_POWER_UP) return "Confirm the restart first";
  if (err > ERR_SENSOR_DIRTY) return "Clear the error first";
  if (locked) return "Cleaning is locked";
  if (catRecent() && !ignoreS) return "A cat was seen in the last minute";
  return "";
}

std::string Genie::start(int slot) {
  if (slot < 0 || slot > TASKLISTS) return "No such tasklist";
  auto why = notReady();
  return why.empty() ? launch(slot ? slot : selected) : why;
}

std::string Genie::startStage(int n, int minutes) {
  if (n < 1 || n > 3) return "No such stage";
  if (minutes < 0 || minutes > 30) return "Drying time must be 0 to 30 minutes";
  auto why = notReady();
  if (!why.empty()) return why;
  auto p = parseTasklist(tasklistText(1));
  if (p.error.empty()) p = cutStage(p, n);
  if (!p.error.empty()) return "Cannot run this stage: " + p.error;
  bool due = pending || startIn;
  int idle = idleS;
  origin.clear();
  run(p, 1, n);
  saveResume(1, 0, n);                             // a single stage is redone whole
  stage = n;
  cleanAfter = due;
  idleBefore = idle;
  if (n == 3 && minutes) limitT = minutes * 600 + 660;   // after the pumping at the start
  return "";
}

std::string Genie::resume() { return resumeRun(false); }
std::string Genie::cancelResume() { return resumeRun(true); }

std::string Genie::resumeRun(bool cleanup) {
  if (!intr.slot) return "Nothing to resume";
  if (service) return "Leave service mode first";
  if (state) return "Already cleaning";
  if (err > ERR_SENSOR_DIRTY && err < ERR_POWER_UP) return "Clear the error first";
  if (!cleanup && locked) return "Cleaning is locked";
  if (catRecent() && !ignoreS) return "A cat was seen in the last minute";
  auto full = parseTasklist(tasklistText(intr.slot));
  if (!full.error.empty()) return "Program " + std::to_string(intr.slot) + ": " + full.error;
  // The arm may have stopped anywhere and the bowl may hold water: raise and drain first.
  Tasklist p;
  p.id = full.id;
  p.tasks = {{Op::ScoopUp, 0}, {Op::Wait, 200}, {Op::ScoopStop, 0},
             {Op::DrainOn, 0}, {Op::Wait, 650}, {Op::WaitFree, 10}, {Op::DrainOff, 0}};
  std::vector<int> org(p.tasks.size(), -1);
  int first = 1;
  if (!cleanup && intr.stage) {
    auto c = cutStage(full, intr.stage);
    if (!c.error.empty()) return "Cannot resume: " + c.error;
    p.tasks.insert(p.tasks.end(), c.tasks.begin(), c.tasks.end());
    org.resize(p.tasks.size(), -1);
    first = intr.stage;
  } else if (!cleanup) {
    size_t at = intr.at, dry = dryStart(full), wash = dry;
    for (size_t i = 0; i < full.tasks.size(); i++) if (full.tasks[i].op == Op::WaterOn) { wash = std::min(i, dry); break; }
    // Put back what was running at that step: the bowl, and while drying the dryer and pump.
    Op bowl = Op::BowlStop;
    bool dryer = false, drain = false;
    for (size_t i = 0; i < at; i++) {
      Op o = full.tasks[i].op;
      if (o == Op::BowlStop || o == Op::BowlCcw || o == Op::BowlCw) bowl = o;
      if (o == Op::DryerOn || o == Op::DryerOff) dryer = o == Op::DryerOn;
      if (o == Op::DrainOn || o == Op::DrainOff) drain = o == Op::DrainOn;
    }
    p.tasks.push_back({bowl, 0});
    if (at >= dry && dryer) p.tasks.push_back({Op::DryerOn, 0});
    if (at >= dry && drain) p.tasks.push_back({Op::DrainOn, 0});
    org.resize(p.tasks.size(), -1);
    for (size_t i = at; i < full.tasks.size(); i++) { p.tasks.push_back(full.tasks[i]); org.push_back((int)i); }
    first = at >= dry ? 3 : at >= wash ? 2 : 1;
    auto why = checkLimits(p.tasks);
    if (!why.empty()) return "Cannot resume: " + why;
  }
  int stageRun = intr.stage, slot = intr.slot;
  origin = cleanup || stageRun ? std::vector<int>() : org;
  secs = full.sections;
  dryAt = dryStart(full);
  run(p, slot, first);
  if (stageRun && !cleanup) saveResume(slot, 0, stageRun);   // still a single stage, if power fails again
  return "";
}

void Genie::raiseArm() { motor(OUT_SCOOP, OUT_SCOOP_DIR, 1, 20); }

std::string Genie::stop() {
  if (!state) return "Not cleaning";
  finish(0);
  raiseArm();                                      // as the original does
  return "";
}

void Genie::allOff() {
  if (state) finish(0); else everythingOff();
  startIn = ignoreS = 0;
  pending = autoMode = false;
  changed();
}

std::string Genie::setAuto(bool on) {
  if (service) return "Leave service mode first";
  if (err == ERR_POWER_UP) return "Confirm the restart first";
  if (on && !cfg.catKind) return "Automatic cleaning needs a cat sensor. Choose one under Settings";
  autoMode = on;
  startIn = 0;
  pending = catIn = false;
  idleS = 0;
  changed();
  return "";
}

std::string Genie::setSelected(int slot) {
  if (slot < 1 || slot > TASKLISTS) return "No such tasklist";
  selected = slot;
  changed();
  return "";
}

std::string Genie::setService(bool on) {
  if (on == service) return "";
  if (state) finish(0);
  everythingOff();
  service = on;
  autoMode = false;
  startIn = 0;
  pending = catIn = false;
  if (on) clearError();
  changed();
  return "";
}

// Service mode limits in seconds, from the original CATGenie.h.
std::string Genie::serviceOutput(const std::string &what, const std::string &a) {
  if (!service) return "Only available in service mode";
  bool on = a == "on";
  if (what == "bowl" && (a == "stop" || a == "ccw" || a == "cw"))
    motor(OUT_BOWL, OUT_BOWL_DIR, a == "stop" ? 0 : a == "ccw" ? 1 : 2, 20 * 60);
  else if (what == "scoop" && (a == "stop" || a == "up" || a == "down"))
    motor(OUT_SCOOP, OUT_SCOOP_DIR, a == "stop" ? 0 : a == "up" ? 1 : 2, 20);
  else if (!on && a != "off") return "Unknown action";
  else if (what == "drain") set(OUT_DRAIN, on, 2 * 60);
  else if (what == "dose") set(OUT_DOSE, on, 10);
  else if (what == "dryer") {
    if (on && out[OUT_WATER]) return "Turn the water off first";
    set(OUT_DRYER, on, 15 * 60);
  } else if (what == "water") {
    if (on && out[OUT_DRYER]) return "Turn the dryer off first";
    if (on && cfg.probe && hal.waterSensor() > cfg.sensFull) return "Water is touching the probes: the bowl is full";
    set(OUT_WATER, on, 110);
  } else return "Unknown output";
  return "";
}

std::string Genie::setLocked(bool on) {
  if (service) return "Leave service mode first";
  locked = on;
  lockedS = 0;
  changed();
  return "";
}

std::string Genie::setChildLock(bool on) {
  if (service) return "Leave service mode first";
  childLock = on;
  changed();
  return "";
}

void Genie::setIgnoreCat(bool on) {
  ignoreS = on ? 3600 : 0;
  changed();
}

void Genie::setError(int e) {
  // Always switch off first, even if another error is already showing.
  if (e != ERR_SENSOR_DIRTY) {
    if (state) finish(0); else everythingOff();
    startIn = 0;
    pending = false;
  }
  if (err > ERR_SENSOR_DIRTY && err < ERR_POWER_UP) return;   // keep the first real error
  err = e;
  changed();
}

void Genie::clearError() {
  if (!err) return;
  if (err == ERR_POWER_UP) rememberState();
  err = 0;
  dirtyS = 0;
  changed();
}

std::string Genie::setConfig(const Params &p) {
  if (state) return "Settings cannot change during cleaning";
  int kind = cfg.catKind;
  auto e = cfg.set(p);
  if (!e.empty()) return e;
  if (cfg.catKind != kind) {                       // forget what the other sensor saw
    if (visitOn) endVisit();
    catIn = catNow = catEver = false;
    catDist = -1;
    startIn = 0;
    pending = false;
    if (!cfg.catKind) autoMode = false;
    changed();
  }
  hal.sensorSetup(cfg.catKind, cfg.catLow, cfg.probe);
  return hal.save("config", cfg.text()) ? "" : "Could not save settings";
}

static std::string slotName(int slot) { return "task" + std::to_string(slot); }

std::string Genie::saveTasklist(int slot, const std::string &text) {
  if (slot < 1 || slot > TASKLISTS) return "No such tasklist";
  if (state) return "Tasklists cannot change during cleaning";
  if (text.size() > 16384) return "File is larger than 16 KB";
  auto p = parseTasklist(text);
  if (!p.error.empty()) return p.error;
  return hal.save(slotName(slot), text) ? "" : "Could not save the tasklist";
}

std::string Genie::resetTasklist(int slot) {
  if (slot < 1 || slot > TASKLISTS) return "No such tasklist";
  if (state) return "Tasklists cannot change during cleaning";
  return hal.save(slotName(slot), "") ? "" : "Could not reset the tasklist";
}

std::string Genie::tasklistText(int slot) {
  auto t = hal.load(slotName(slot));
  return t.empty() ? builtinTasklist(slot) : t;
}

void Genie::button() {
  if (state) { stop(); return; }                   // stopping always works, even with child lock
  if (childLock || service) return;
  if (err) clearError(); else start(0);
}

// ---------------------------------------------------------------- status

std::string Genie::info() {
  static const char *PHASE[] = {"", "scooping", "washing", "drying"};
  if (err > ERR_SENSOR_DIRTY && err < ERR_POWER_UP) return "Error: " + std::to_string(err);
  if (service) return "Service mode !!!!";
  if (state) return "Cleaning - time to go (min): " + std::to_string(remaining() / 60) + " - " + PHASE[state];
  if (intr.slot) return "Interrupted during " + intr.name;
  if (err == ERR_POWER_UP) return "Restart after power-on";
  if (quietTime()) return "Outside global cleaning times";
  if (locked) return "Cleaning is locked";
  if (pending) return "Start cleaning pending";
  if (startIn) return "Start cleaning in: " + std::to_string((startIn + 59) / 60) + " Minutes";
  return "Ready";
}

std::string Genie::mqttState() {
  auto sw = [](bool b) { return std::string(b ? "ON@" : "OFF@"); };
  return info() + "@" + std::to_string(autoMode ? 5 : selected) + "@" + sw(err > ERR_SENSOR_DIRTY) + sw(locked) +
         sw(childLock) + sw(err == ERR_SENSOR_DIRTY) + std::to_string(water) + "@";
}

void Genie::mqttCommand(const std::string &m) {
  auto at = m.find('@');
  std::string key = m.substr(0, at), val = at == std::string::npos ? "" : m.substr(at + 1);
  val = val.substr(0, val.find_first_of("@\r\n "));
  if (service) { changed(); return; }
  bool on = val == "ON", off = val == "OFF";
  if (key == "CATError") { if (on) setError(ERR_MQTT); else if (off) clearError(); }
  else if (key == "CATLocked") { if (on || off) setLocked(on); }
  else if (key == "CATChildLock") { if (on || off) setChildLock(on); }
  else if (key == "CATProgram") {
    int n = atoi(val.c_str());
    if (val == "5") setAuto(true);
    else if (val == "0" || (n >= 1 && n <= 4)) { if (setAuto(false).empty()) setSelected(n ? n : 1); }
  } else if (key == "CATStartCleaning") { if (on && !ignoreS && cfg.catKind) start(0); }
  changed();
}

std::string Genie::statusJson() {
  auto b = [](bool v) { return std::string(v ? "true" : "false"); };
  std::string s = "{\"state\":" + std::to_string(state) + ",\"running\":" + std::to_string(running) +
    ",\"remaining\":" + std::to_string(remaining()) + ",\"total\":" + std::to_string(!state ? 0 : limitT && limitT / 10 < prog.seconds() ? limitT / 10 : prog.seconds()) +
    ",\"error\":" + std::to_string(err) + ",\"auto\":" + b(autoMode) + ",\"selected\":" + std::to_string(selected) +
    ",\"locked\":" + b(locked) + ",\"childLock\":" + b(childLock) + ",\"service\":" + b(service) +
    ",\"pending\":" + b(pending) + ",\"startIn\":" + std::to_string(startIn) + ",\"quiet\":" + b(quietTime()) +
    ",\"cat\":" + b(catNow) + ",\"catRecent\":" + b(catRecent()) + ",\"catKind\":" + std::to_string(cfg.catKind) +
    ",\"catMm\":" + std::to_string(cfg.catKind == CAT_TOF ? catDist : -1) + ",\"ignoreCat\":" + std::to_string(ignoreS) +
    ",\"visits\":" + std::to_string(visits.changes) + ",\"visitFor\":" + std::to_string(visitOn && catNow ? (int)((now - visitFrom) / 1000) : -1) + ",\"water\":" + std::to_string(water) +
    ",\"idle\":" + std::to_string(idleS) + ",\"interrupted\":" + jsonStr(intr.slot ? intr.name : "") +
    ",\"intrList\":" + std::to_string(intr.slot) +
    ",\"resumeIn\":" + std::to_string(intr.slot && cfg.resume && cfg.catKind && err == ERR_POWER_UP ? std::max(0, 180 - upS) : -1) + ",\"clock\":" + std::to_string(hal.minuteOfDay()) + ",\"out\":{";
  for (int i = 0; i < OUT_COUNT; i++) s += (i ? ",\"" : "\"") + std::string(OUT_NAMES[i]) + "\":" + b(out[i]);
  s += "},\"onFor\":{";                           // seconds each running part has been on
  bool first = true;
  for (int i = 0; i < OUT_COUNT; i++) if (out[i]) {
    s += (first ? "\"" : ",\"") + std::string(OUT_NAMES[i]) + "\":" + std::to_string((now - outSince[i]) / 1000);
    first = false;
  }
  s += "}";
  if (state) {
    s += ",\"stage\":" + std::to_string(stage) + ",\"phases\":[" + std::to_string(phaseT[1] / 10) + "," + std::to_string(phaseT[2] / 10) + "," + std::to_string(phaseT[3] / 10) +
         "],\"step\":" + std::to_string(ptr + 1) + ",\"steps\":" + std::to_string(prog.tasks.size()) +
         ",\"stepFor\":" + std::to_string(stepT / 10) + ",\"stepMax\":" + std::to_string((stepMax + 9) / 10) +
         ",\"wait\":" + std::to_string(waitWater) + ",\"slowDrain\":" + b(slowDrain());
  }
  return s + "}";
}
