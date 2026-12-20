// Runs the real control code against the simulated machine. See Makefile.
#include "api.h"
#include "improv.h"
#include "simplant.h"
#include <cstdio>

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

struct Rig : Hal {
  SimPlant p;
  bool cat = false;
  int minute = 12 * 60;
  std::map<std::string, std::string> disk{{"config", "catKind=1"}};
  uint32_t t = 1000;
  uint32_t waterMs = 0, dryerMs = 0;
  double maxLevel = 0;
  int hotSwitch = 0, bothOn = 0, saves = 0, resumeSaves = 0;
  void setOutput(Output o, bool on) override {
    if (o == OUT_BOWL_DIR && on != p.out[o] && p.out[OUT_BOWL]) hotSwitch++;
    if (o == OUT_SCOOP_DIR && on != p.out[o] && p.out[OUT_SCOOP]) hotSwitch++;
    p.out[o] = on;
    if (p.out[OUT_WATER] && p.out[OUT_DRYER]) bothOn++;
  }
  void pauseMs(uint32_t) override {}
  int waterSensor() override { return p.sensor(); }
  bool waterValveOn() override { return p.valveOn(); }
  bool dryerOk() override { return !p.out[OUT_DRYER] || !p.fuseBlown; }
  bool catSeen() override { return cat != catLow; }      // the pin, as the module drives it
  bool catLow = false, probe = false;
  int mm = 8190, kind = -1;
  int catDistance() override { return mm; }
  void sensorSetup(int k, bool l, bool pr) override { kind = k; catLow = l; probe = pr; }
  int minuteOfDay() override { return minute; }
  std::string load(const std::string &n) override { return disk[n]; }
  bool save(const std::string &n, const std::string &d) override { (n == "resume" ? resumeSaves : saves)++; disk[n] = d; return true; }
  bool anyOn() { for (bool b : p.out) if (b) return true; return false; }
  void run(Genie &g, double s) {
    for (int i = 0; i < s * 50; i++) {
      t += 20; p.step(0.02); if (p.level > maxLevel) maxLevel = p.level;
      if (p.out[OUT_WATER]) waterMs += 20;
      if (p.out[OUT_DRYER]) dryerMs += 20;
      g.tick(t);
    }
  }
};

static std::string list(const std::string &body) { return "<CATGenie>\ntasklist start 1\n" + body + "\ntasklist end\n"; }

int main() {
  // --- parser
  for (int i = 1; i <= 5; i++) {
    auto p = parseTasklist(builtinTasklist(i));
    CHECK(p.error.empty() && p.tasks.size() > 50);
    printf("tasklist %d: %zu steps, %u s\n", i, p.tasks.size(), p.seconds());
  }
  CHECK(parseTasklist(list("wait 0.6")).tasks[0].arg == 6);
  CHECK(parseTasklist("<CATGenie>\r\ntasklist start 2\r\nbowl cw\r\ntasklist end\r\n").id == 2);
  for (auto bad : {"wait", "wait x", "wait 0", "wait -1", "wait nan", "bowl up", "explode on", "water on\nwait 5",
                   "dryer on\nwait 5", "water on\nwait 130\nwater stop", "dryer on\nwait 3000\ndryer stop",
                   "dryer on\nwater on\nwait 1\nwater stop\ndryer stop"})
    CHECK(!parseTasklist(list(bad)).error.empty());
  CHECK(!parseTasklist("").error.empty());
  CHECK(!parseTasklist("<CATGenie>\ntasklist start 9\nwait 1\ntasklist end").error.empty());
  CHECK(!parseTasklist("<CATGenie>\ntasklist start 1\nwait 1").error.empty());
  CHECK(parseForm("a=1+2%26&b=")["a"] == "1 2&");

  // --- power up needs confirmation, then a full cycle runs to the end
  { Rig r; Genie g(r); g.begin(r.t);
    CHECK(!g.start(1).empty() && !r.anyOn());
    g.clearError();
    CHECK(g.start(1).empty() && g.cleaning());
    CHECK(!g.start(1).empty());
    CHECK(!g.setConfig(parseForm("delayMin=9")).empty());
    int secs = 0; while (g.cleaning() && secs < 7200) { r.run(g, 1); secs++; }
    printf("full cycle: %d s, water %u s, dryer %u s\n", secs, r.waterMs / 1000, r.dryerMs / 1000);
    CHECK(g.error() == 0 && !r.anyOn() && secs > 1500 && secs < 3600);
    CHECK(r.hotSwitch == 0 && r.bothOn == 0 && r.p.level < 0.1 && r.disk["state"] == "0" && r.saves < 10);
    CHECK(r.waterMs > 90000 && r.dryerMs > 600000);
    printf("resume file writes per cycle: %d\n", r.resumeSaves);
    CHECK(r.resumeSaves < 40 && r.disk["resume"].empty()); }

  // --- faults
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.noWater = true; g.start(2); r.run(g, 5);
    CHECK(g.error() == ERR_FILL && !r.anyOn()); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); g.setConfig(parseForm("valveCheck=0")); r.p.noWater = true;
    g.start(2); r.run(g, 200); CHECK(g.error() == ERR_FILL && !r.anyOn() && r.waterMs < 120000); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.fuseBlown = true; g.start(3); r.run(g, 200);
    CHECK(g.error() == ERR_DRYER_FUSE && !r.anyOn() && r.dryerMs < 4000); }
  // --- single stages
  for (int n = 1; n <= 3; n++) {
    auto p = cutStage(parseTasklist(builtinTasklist(1)), n);
    CHECK(p.error.empty());
    printf("stage %d: %zu steps, %u s\n", n, p.tasks.size(), p.seconds());
    for (auto &k : p.tasks) {
      if (n != 2) CHECK(k.op != Op::WaterOn);
      if (n != 3) CHECK(k.op != Op::DryerOn);
      if (n == 3) CHECK(k.op != Op::DoseOn);
    }
    Rig r; Genie g(r); g.begin(r.t); g.clearError();
    CHECK(g.startStage(n, 0).empty());
    r.run(g, 3000);
    CHECK(!g.cleaning() && !g.error() && !r.anyOn() && !r.hotSwitch && !r.bothOn && r.p.level < 0.6);
  }
  CHECK(!cutStage(parseTasklist(list("bowl cw\nwait 1")), 2).error.empty());
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); CHECK(g.startStage(3, 10).empty());   // ten minutes of drying
    r.run(g, 400); CHECK(g.cleaning() && r.p.out[OUT_DRYER]);
    r.run(g, 275); CHECK(!g.cleaning() && !r.p.out[OUT_DRYER] && r.p.out[OUT_SCOOP]);
    CHECK(r.dryerMs > 595000 && r.dryerMs < 605000);
    r.run(g, 25); CHECK(!r.anyOn() && !g.error()); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.level = 1; g.startStage(3, 5);    // leftover water goes first
    r.run(g, 30); CHECK(!r.p.out[OUT_DRYER]); r.run(g, 60); CHECK(r.p.out[OUT_DRYER] && r.p.level < 0.1); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.level = 1; r.p.drainBlocked = true; g.startStage(3, 5);
    r.run(g, 200); CHECK(g.error() == ERR_DRAIN && !r.dryerMs && !r.anyOn()); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.drainBlocked = true; g.startStage(2, 0);
    r.run(g, 2000); CHECK(g.error() && !r.anyOn()); }
  { Rig r; Genie g(r); g.begin(r.t); CHECK(!g.startStage(3, 5).empty()); g.clearError(); r.cat = true; r.run(g, 1);
    CHECK(!g.startStage(3, 5).empty()); r.cat = false; r.run(g, 61);
    CHECK(!g.startStage(0, 5).empty() && !g.startStage(4, 5).empty() && !g.startStage(3, 31).empty()); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); g.setAuto(true); r.cat = true; r.run(g, 10); r.cat = false; r.run(g, 70);
    CHECK(g.startStage(1, 0).empty()); r.run(g, 420); CHECK(!g.cleaning());              // the cleaning that was due still runs
    r.run(g, 310); CHECK(g.cleaning()); g.stop(); r.run(g, 600); CHECK(!g.cleaning()); }

  // --- ignoring the cat sensor
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.cat = true; r.run(g, 5);
    CHECK(!g.start(1).empty()); g.setIgnoreCat(true); CHECK(g.start(1).empty()); r.run(g, 5); CHECK(g.stop().empty());
    r.run(g, 3610); CHECK(!g.start(1).empty());                                         // ends after an hour
    g.setIgnoreCat(true); g.allOff(); CHECK(!g.start(1).empty());
    g.setIgnoreCat(true); g.mqttCommand("CATStartCleaning@ON@"); CHECK(!g.cleaning());
    g.setAuto(true); r.cat = false; r.run(g, 1); r.cat = true; r.run(g, 10); r.cat = false;
    r.run(g, 1500); CHECK(!g.cleaning());                                                // nothing automatic meanwhile
    g.setIgnoreCat(false); r.run(g, 5); CHECK(g.cleaning()); }

  // --- progress for the page
  { Rig r; Genie g(r); g.begin(r.t); g.clearError();
    CHECK(g.statusJson().find("phases") == std::string::npos);
    g.start(1); r.run(g, 5);
    auto s = g.statusJson();
    CHECK(s.find("\"phases\":[4,0,0]") != std::string::npos || s.find("\"phases\":[5,0,0]") != std::string::npos);
    CHECK(s.find("\"onFor\":{\"bowl\":") != std::string::npos);
    CHECK(s.find("\"stepMax\":15") != std::string::npos);
    bool warned = false;
    for (int i = 0; i < 3000 && g.cleaning(); i++) { r.run(g, 1); warned |= g.statusJson().find("\"slowDrain\":true") != std::string::npos; }
    CHECK(!warned && !g.error()); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.drainBlocked = true; g.start(1);
    bool warned = false;
    for (int i = 0; i < 3000 && g.cleaning() && !warned; i++) { r.run(g, 1); warned = g.statusJson().find("\"slowDrain\":true") != std::string::npos; }
    CHECK(warned && g.cleaning()); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.drainBlocked = true; g.start(2); r.run(g, 3600);
    CHECK(g.error() == ERR_FILL && !r.anyOn()); }                                      // still full at the second fill
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.drainBlocked = true; r.p.level = 1; g.start(3); r.run(g, 3600);
    CHECK(g.error() == ERR_DRAIN && !r.anyOn()); }

  // --- stop raises the arm for 20 s then everything is off
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); g.start(1); r.run(g, 5);
    CHECK(r.p.out[OUT_SCOOP] && !r.p.out[OUT_SCOOP_DIR]); g.setChildLock(true); g.button();
    CHECK(!g.cleaning() && r.p.out[OUT_SCOOP] && r.p.out[OUT_SCOOP_DIR] && !r.p.out[OUT_BOWL]);
    r.run(g, 21); CHECK(!r.anyOn());
    g.button(); CHECK(!g.cleaning()); }

  // --- automatic cleaning after a cat visit
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); g.setAuto(true);
    r.cat = true; r.run(g, 2); r.cat = false; r.run(g, 600); CHECK(!g.cleaning());     // too short
    r.cat = true; r.run(g, 30); CHECK(!g.start(1).empty());
    r.run(g, 600); CHECK(!g.cleaning());                                              // still inside
    r.cat = false; r.run(g, 290); CHECK(!g.cleaning());
    r.run(g, 15); CHECK(g.cleaning()); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); g.setAuto(true);                  // quiet hours and lock
    g.setConfig(parseForm("quiet1From=1320&quiet1To=420")); r.minute = 1400;
    r.cat = true; r.run(g, 10); r.cat = false; r.run(g, 900); CHECK(!g.cleaning());
    g.setLocked(true); r.minute = 430; r.run(g, 5); CHECK(!g.cleaning());
    r.run(g, 3600); CHECK(g.cleaning()); }                                            // lock expires after an hour
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); g.setAuto(true); g.setConfig(parseForm("forceHours=1"));
    r.run(g, 3500); CHECK(!g.cleaning()); r.run(g, 200); CHECK(g.cleaning()); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.cat = true; r.run(g, 10); r.cat = false; r.run(g, 900);
    CHECK(!g.cleaning()); }                                                            // manual mode never starts

  // --- power cut in the middle of a wash
  { Rig r; Genie a(r); a.begin(r.t); a.clearError(); a.setConfig(parseForm("powerTask=2")); a.start(1);
    while (r.disk["state"] != "2") r.run(a, 1);
    Genie b(r); b.begin(r.t); CHECK(!r.anyOn() && b.cfg.powerTask == 2);
    r.run(b, 170); CHECK(!b.cleaning()); r.run(b, 15); CHECK(b.cleaning()); }
  { Rig r; r.disk["state"] = "2"; Genie b(r); b.begin(r.t); r.run(b, 300);
    CHECK(!b.cleaning() && b.error() == 0 && r.disk["state"] == "0"); }

  // --- service mode limits, and a repeated fault always cuts the output
  { Rig r; Genie g(r); g.begin(r.t); CHECK(!g.serviceOutput("water", "on").empty());
    g.setService(true); r.p.noWater = true;
    CHECK(g.serviceOutput("water", "on").empty() && !g.serviceOutput("dryer", "on").empty());
    r.run(g, 109); CHECK(r.p.out[OUT_WATER]); r.run(g, 2); CHECK(!r.p.out[OUT_WATER]);
    g.serviceOutput("bowl", "cw"); g.serviceOutput("bowl", "ccw"); CHECK(r.hotSwitch == 0 && !r.p.out[OUT_BOWL_DIR]);
    r.p.fuseBlown = true;
    for (int i = 0; i < 2; i++) { g.serviceOutput("dryer", "on"); r.run(g, 4); CHECK(!r.p.out[OUT_DRYER] && g.error() == ERR_DRYER_FUSE); }
    g.serviceOutput("drain", "on"); g.setService(false); CHECK(!r.anyOn()); }

  // --- a cat sensor module that pulls low, and the metal probe setting
  { Rig r; Genie g(r); g.begin(r.t); g.clearError();
    CHECK(g.setConfig(parseForm("catLow=1&probe=1&sensService=60&sensFree=78&sensFull=108")).empty());
    CHECK(r.catLow && r.probe && r.disk["config"].find("catLow=1&probe=1") != std::string::npos);
    r.run(g, 1); CHECK(g.statusJson().find("\"cat\":false") != std::string::npos && g.start(1).empty());
    g.stop(); r.run(g, 70); r.cat = true; r.run(g, 1);
    CHECK(g.statusJson().find("\"cat\":true") != std::string::npos && !g.start(1).empty());
    Rig r2; r2.disk = r.disk; Genie g2(r2); g2.begin(r2.t); CHECK(r2.catLow && r2.probe && g2.cfg.catLow);
    CHECK(g.setConfig(parseForm("catLow=0&probe=0")).empty() && !r.catLow && !r.probe); }

  // --- metal probes: water at the probes always closes the valve
  auto cuts = [](Genie &g) { int n = 0; for (auto &e : g.log.items) n += e.code == LOG_WATER_CUT; return n; };
  { Rig r; Genie g(r); g.begin(r.t); g.setConfig(parseForm("probe=1&sensService=100&sensFree=500&sensFull=800"));
    g.setService(true); CHECK(g.serviceOutput("water", "on").empty());
    r.run(g, 60); CHECK(!r.p.out[OUT_WATER] && r.maxLevel < 1.01 && cuts(g) == 1);          // test mode
    CHECK(!g.serviceOutput("water", "on").empty() && !r.p.out[OUT_WATER]);                    // and it will not reopen
    g.setService(false); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); g.setConfig(parseForm("probe=1&sensService=100&sensFree=500&sensFull=800"));
    r.disk["task4"] = "<CATGenie>\ntasklist start 4\nwater on\nwait 60\nwater stop\nwait 1\ntasklist end\n";
    CHECK(g.start(4).empty()); r.run(g, 50);                                                  // a program that would overfill
    CHECK(!r.p.out[OUT_WATER] && r.maxLevel < 1.01 && cuts(g) == 1); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); g.setConfig(parseForm("probe=1&sensService=100&sensFree=500&sensFull=800"));
    g.start(1); int secs = 0; while (g.cleaning() && secs < 7200) { r.run(g, 1); secs++; }
    CHECK(g.error() == 0 && r.maxLevel < 1.01 && cuts(g) == 0); }                             // normal fills are not logged
  { Rig r; Genie g(r); g.begin(r.t); g.setService(true); g.serviceOutput("water", "on");     // optical sensor: unchanged
    r.run(g, 60); CHECK(r.p.out[OUT_WATER]); g.setService(false); }

  // --- no cat sensor, the default: by hand only
  { Rig r; r.disk.clear(); Genie g(r); g.begin(r.t); r.cat = true; r.mm = 50;
    CHECK(g.cfg.catKind == CAT_NONE && r.kind == CAT_NONE);
    r.run(g, 200); CHECK(g.error() == 0 && g.mqttState().find("@5@") == std::string::npos);   // not automatic after start-up
    CHECK(!g.setAuto(true).empty()); g.mqttCommand("CATProgram@5"); g.mqttCommand("CATStartCleaning@ON"); CHECK(!g.cleaning());
    g.setConfig(parseForm("forceHours=1")); r.run(g, 2 * 3600); CHECK(!g.cleaning());
    CHECK(g.start(1).empty()); g.stop(); }
  { Rig r; r.disk["config"] = "powerTask=2"; r.disk["state"] = "2"; Genie g(r); g.begin(r.t);  // nor after a power cut
    r.run(g, 600); CHECK(!g.cleaning() && !g.error()); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); g.setAuto(true); r.cat = true; r.run(g, 10); r.cat = false; r.run(g, 70);
    CHECK(g.setConfig(parseForm("catKind=0")).empty()); r.run(g, 3600);                         // turned off with a cleaning due
    CHECK(!g.cleaning() && g.statusJson().find("\"auto\":false") != std::string::npos); }
  { Rig r; Genie g(r); g.begin(r.t); CHECK(!g.setConfig(parseForm("catKind=3")).empty() && !g.setConfig(parseForm("catMm=5")).empty()); }

  // --- VL53L0X distance sensor
  { Rig r; r.disk["config"] = "catKind=2&catMm=250"; Genie g(r); g.begin(r.t); g.clearError(); CHECK(r.kind == CAT_TOF);
    r.run(g, 1); CHECK(g.start(1).empty()); g.stop(); r.run(g, 30);
    r.mm = 249; r.run(g, 1); CHECK(!g.start(1).empty() && g.statusJson().find("\"catMm\":249") != std::string::npos);
    r.mm = 250; r.run(g, 61); CHECK(g.start(1).empty()); g.stop(); r.run(g, 30);
    r.mm = -1; r.run(g, 1); CHECK(!g.start(1).empty());                                        // unplugged blocks cleaning
    r.mm = 8190; r.run(g, 61); CHECK(g.start(1).empty()); }
  { Rig r; r.disk["config"] = "catKind=2"; Genie g(r); g.begin(r.t); g.clearError(); g.setAuto(true);
    r.mm = -1; r.run(g, 60); r.mm = 8190; r.run(g, 1200); CHECK(!g.cleaning());                 // a fault is not a visit
    r.mm = 100; r.run(g, 10); r.mm = 8190; r.run(g, 100);
    r.mm = -1; r.run(g, 1200); CHECK(!g.cleaning());                                           // nor does it let a due cleaning start
    r.mm = 8190; r.run(g, 290); CHECK(!g.cleaning()); r.run(g, 15); CHECK(g.cleaning()); }
  { Rig r; r.disk["config"] = "catKind=2&forceHours=1"; Genie g(r); g.begin(r.t); g.clearError(); g.setAuto(true);
    r.mm = -1; r.run(g, 2 * 3600); CHECK(!g.cleaning()); r.mm = 8190; r.run(g, 280); CHECK(!g.cleaning());   // the usual wait first
    r.run(g, 30); CHECK(g.cleaning()); }

  // --- dirty sensor, clock wrap-around, settings, MQTT, API
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.level = 0.7; r.run(g, 1190); CHECK(!g.error());
    r.run(g, 20); CHECK(g.error() == ERR_SENSOR_DIRTY); r.p.level = 0; r.run(g, 2); CHECK(!g.error()); }
  { Rig r; r.t = 0xFFFFFFFFu - 600000; Genie g(r); g.begin(r.t); g.clearError(); g.start(1);
    int s = 0; while (g.cleaning() && s < 7200) { r.run(g, 1); s++; } CHECK(g.error() == 0 && s > 1500); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError();
    CHECK(!g.setConfig(parseForm("delayMin=0")).empty() && g.cfg.delayMin == 5);
    CHECK(!g.setConfig(parseForm("sensFree=900")).empty() && g.cfg.sensFree == 580);
    CHECK(g.mqttState() == "Ready@1@OFF@OFF@OFF@OFF@0@");
    g.mqttCommand("CATProgram@5"); CHECK(g.mqttState().find("Ready@5@") == 0);
    g.mqttCommand("CATProgram@2"); g.mqttCommand("CATStartCleaning@ON"); CHECK(g.cleaning());
    g.mqttCommand("CATError@ON"); CHECK(g.error() == ERR_MQTT && !r.anyOn());
    g.mqttCommand("CATError@OFF"); CHECK(g.error() == 0);
    Reply a; CHECK(apiHandle(g, true, "/api/tasklist/4", "text=rubbish", a) && a.code == 400);
    CHECK(apiHandle(g, true, "/api/cmd", "do=nope", a) && a.code == 400);
    CHECK(!apiHandle(g, false, "/api/other", "", a)); }

  // --- resuming after a power cut
  { auto full = parseTasklist(builtinTasklist(1));
    std::vector<std::string> names; for (auto &s : full.sections) names.push_back(s.name);
    CHECK(names == (std::vector<std::string>{"Scoop 1", "Scoop 2", "Scoop 3", "Wash 1", "Wash 2", "Wash 3", "Drying"}));
    CHECK(full.sections[0].at == 0 && full.sections[6].at == dryStart(full));
    auto plain = parseTasklist(list("bowl cw\nwait 1\nwater on\nwater waitin 5\nwater stop\ndryer on\nwait 1\ndryer stop"));
    CHECK(plain.sections.size() == 3 && plain.sections[1].name == "Washing" && plain.sections[1].at == 2 && plain.sections[2].at == 5);
    size_t wash2 = full.sections[4].at;
    auto has = [](Genie &g, const std::string &s) { return g.statusJson().find(s) != std::string::npos; };
    auto atOf = [](Rig &r) { auto p = parseForm(r.disk["resume"]); return p.count("at") ? atoi(p["at"].c_str()) : -1; };
    // Runs a full cleaning and cuts the power once the saved place reaches "at", plus some seconds.
    auto cut = [&](Rig &r, std::string cfg, size_t at, int extra) {
      r.disk["config"] = cfg;
      Genie g(r); g.begin(r.t); g.clearError(); g.start(1);
      int s = 0; while (g.cleaning() && atOf(r) < (int)at && s < 4000) { r.run(g, 1); s++; }
      r.run(g, extra);
      for (auto &o : r.p.out) o = false;                // the power goes
    };

    // With a cat sensor: offered, then resumes by itself after 3 minutes, and finishes without overfilling.
    { Rig r; cut(r, "catKind=1", wash2, 20);
      CHECK(atOf(r) == (int)wash2 && r.p.level > 0.3);    // stopped with water in the bowl
      Genie g(r); g.begin(r.t);
      CHECK(has(g, "\"interrupted\":\"Wash 2\"") && g.info() == "Interrupted during Wash 2" && has(g, "\"resumeIn\":180"));
      r.run(g, 170); CHECK(!g.cleaning());
      r.run(g, 15); CHECK(g.cleaning() && g.error() == 0 && r.p.out[OUT_SCOOP] && r.p.out[OUT_SCOOP_DIR]);   // arm going up first
      r.maxLevel = 0; r.waterMs = 0;
      int s = 0; while (g.cleaning() && s < 4000) { r.run(g, 1); s++; }
      printf("resumed from Wash 2: %d s, water %u s\n", s, r.waterMs / 1000);
      CHECK(g.error() == 0 && !r.anyOn() && r.p.level < 0.1 && r.maxLevel <= 1.1 && r.waterMs < 120000);
      CHECK(r.disk["resume"].empty() && has(g, "\"interrupted\":\"\"") && s > 1500 && s < 2500); }

    // Without a cat sensor it waits for a person, after the restart notice has gone.
    { Rig r; cut(r, "catKind=0", wash2, 5);
      Genie g(r); g.begin(r.t); r.run(g, 400);
      CHECK(!g.cleaning() && g.error() == 0 && has(g, "\"interrupted\":\"Wash 2\"") && has(g, "\"resumeIn\":-1"));
      CHECK(g.resume().empty() && g.cleaning() && has(g, "\"interrupted\":\"\""));
      r.run(g, 30); CHECK(!r.disk["resume"].empty());     // the file stays until a new place is reached
      g.stop(); CHECK(r.disk["resume"].empty() && !g.cleaning()); }

    // Cancel drains and raises the arm, then nothing is left to resume.
    { Rig r; cut(r, "catKind=0", wash2, 20);
      Genie g(r); g.begin(r.t);
      CHECK(g.cancelResume().empty() && g.cleaning());
      int s = 0; while (g.cleaning() && s < 300) { r.run(g, 1); s++; }
      CHECK(s > 80 && s < 100 && g.error() == 0 && r.p.level < 0.1 && r.disk["resume"].empty() && !r.anyOn());
      CHECK(!g.resume().empty()); }

    // Turned off: the old behaviour, nothing offered.
    { Rig r; cut(r, "catKind=0&resume=0", wash2, 5);
      Genie g(r); g.begin(r.t); CHECK(has(g, "\"interrupted\":\"Wash 2\"")); r.run(g, 200);
      CHECK(!g.cleaning()); }

    // Drying goes on from the last minute written down, with the dryer back on after draining.
    { Rig r; cut(r, "catKind=0", dryStart(full) + 1, 300);
      int at = atOf(r); CHECK(at > (int)dryStart(full));
      Genie g(r); g.begin(r.t); CHECK(has(g, "\"interrupted\":\"Drying\""));
      g.resume(); r.run(g, 95); CHECK(r.p.out[OUT_DRYER] && !r.p.out[OUT_WATER]);
      r.dryerMs = 0; int s = 0; while (g.cleaning() && s < 3000) { r.run(g, 1); s++; }
      printf("resumed drying: %d s, dryer %u s\n", s, r.dryerMs / 1000);
      CHECK(g.error() == 0 && s < 1100 && r.disk["resume"].empty()); }

    // A single stage is redone whole.
    { Rig r; r.disk["config"] = "catKind=0"; Genie g(r); g.begin(r.t); g.clearError();
      CHECK(g.startStage(2, 0).empty()); r.run(g, 200); for (auto &o : r.p.out) o = false;
      Genie g2(r); g2.begin(r.t); CHECK(has(g2, "\"interrupted\":\"Washing\""));
      CHECK(g2.resume().empty()); int s = 0; while (g2.cleaning() && s < 3000) { r.run(g2, 1); s++; }
      CHECK(g2.error() == 0 && r.p.level < 0.1 && r.disk["resume"].empty()); }

    // An error ends it: nothing to resume after that.
    { Rig r; r.disk["config"] = "catKind=0"; Genie g(r); g.begin(r.t); g.clearError(); g.start(1);
      r.run(g, 400); r.p.noWater = true; int s = 0; while (g.cleaning() && s < 600) { r.run(g, 1); s++; }
      CHECK(g.error() == ERR_FILL && r.disk["resume"].empty()); }
  }

  // --- Bluetooth Wi-Fi setup packets
  { auto pkt = [](std::vector<uint8_t> v) { uint8_t c = 0; for (auto b : v) c += b; v.push_back(c); return v; };
    auto parse = [](const std::vector<uint8_t> &v) { return improv::parse(v.data(), v.size()); };
    auto ok = parse(pkt({1, 15, 4, 'h', 'o', 'm', 'e', 9, 's', 'e', 'c', 'r', 'e', 't', '1', '2', '3'}));
    CHECK(ok.error == improv::NONE && ok.command == improv::WIFI && ok.ssid == "home" && ok.pass == "secret123");
    auto open = parse(pkt({1, 6, 4, 'h', 'o', 'm', 'e', 0}));
    CHECK(open.error == improv::NONE && open.pass.empty());
    auto badSum = pkt({1, 6, 4, 'h', 'o', 'm', 'e', 0}); badSum.back()++;
    CHECK(parse(badSum).error == improv::BAD_PACKET);
    CHECK(parse(pkt({1, 5, 4, 'h', 'o', 'm', 'e'})).error == improv::BAD_PACKET);           // no password length
    CHECK(parse(pkt({1, 6, 9, 'h', 'o', 'm', 'e', 0})).error == improv::BAD_PACKET);        // name runs past the end
    CHECK(parse(pkt({1, 7, 4, 'h', 'o', 'm', 'e', 0, 'x'})).error == improv::BAD_PACKET);   // extra byte
    CHECK(parse(pkt({1, 2, 0, 0})).error == improv::NO_CONNECT);                            // empty name
    CHECK(parse(pkt({1, 9, 4, 'h', 'o', 'm', 'e', 3, 'a', 'b', 'c'})).error == improv::NO_CONNECT);  // short password
    CHECK(parse(pkt({3, 0})).command == improv::DEVICE_INFO && parse(pkt({3, 0})).error == improv::NONE);
    CHECK(parse(pkt({2, 0})).error == improv::UNKNOWN_COMMAND);
    CHECK(parse({1}).error == improv::BAD_PACKET && parse({}).error == improv::BAD_PACKET);
    auto r = improv::result(1, {"http://x"});
    CHECK(r == std::string("\x01\x09\x08http://x", 11) + (char)(1 + 9 + 8 + 'h' + 't' + 't' + 'p' + ':' + '/' + '/' + 'x')); }

  // --- the log: errors as they come and go, cleanings, kept through a restart, never over its limits
  { Rig r; Genie g(r); g.begin(r.t);
    r.run(g, 1.1);
    CHECK(g.log.items.size() == 1 && g.log.items[0].kind == 'e' && g.log.items[0].code == ERR_POWER_UP);
    g.clearError(); r.run(g, 1);
    CHECK(g.log.items.back().kind == 'c' && g.log.items.back().code == ERR_POWER_UP);
    CHECK(g.start(1).empty()); r.run(g, 1);
    CHECK(g.log.items.back().code == LOG_CLEAN_START && g.log.items.back().detail == "1");
    g.stop(); int secs = 0; while (g.cleaning() && secs < 600) { r.run(g, 1); secs++; }
    r.run(g, 1);
    bool ended = false; for (auto &e : g.log.items) ended |= e.code == LOG_CLEAN_END;
    CHECK(ended);
    g.setError(ERR_DRAIN); r.run(g, 1); g.clearError(); r.run(g, 1);
    auto n = g.log.items.size();
    CHECK(g.log.items[n - 2].kind == 'e' && g.log.items[n - 2].code == ERR_DRAIN && g.log.items[n - 1].kind == 'c');
    Genie g2(r); g2.begin(r.t);
    CHECK(g2.log.items.size() == n && !g2.log.items[0].thisBoot);
    for (int i = 0; i < 300; i++) { g2.note('e', ERR_FILL); g2.note('i', LOG_CLEAN_START, "1"); }
    CHECK((int)g2.log.items.size() == EventLog::MAX_ERRORS + EventLog::MAX_EVENTS && r.disk["log"].size() < 8500);
    Reply rep; CHECK(apiHandle(g2, false, "/api/log", "", rep) && rep.body.find("\"e\":[{") != std::string::npos);
    CHECK(apiHandle(g2, true, "/api/log", "do=clear", rep) && g2.log.items.empty() && r.disk["log"].empty()); }

  // --- cat visits
  { Rig r; r.disk["config"] = "catKind=2&catMm=250"; Genie g(r); g.begin(r.t); g.clearError();
    r.run(g, 5); CHECK(g.visits.items.empty());
    r.mm = 120; r.run(g, 10); r.mm = 180; r.run(g, 5);                    // in for 15 s, closest 120 mm
    CHECK(g.statusJson().find("\"visitFor\":14") != std::string::npos);
    r.mm = 8190; r.run(g, 20); CHECK(g.visits.items.empty());             // gone, but not for long enough yet
    CHECK(g.statusJson().find("\"visitFor\":-1") != std::string::npos);
    r.run(g, 15); CHECK(g.visits.items.size() == 1);
    auto &v = g.visits.items[0];
    CHECK(v.secs >= 14 && v.secs <= 15 && v.mm == 120 && !v.cleaning && v.thisBoot && v.t == 0 && v.up >= 5 && v.up <= 6);
    CHECK(!r.disk["visits"].empty());
    r.mm = 100; r.run(g, 1); r.mm = 8190; r.run(g, 40); CHECK(g.visits.items.size() == 1);        // too short: noise
    r.mm = 100; r.run(g, 5); r.mm = 8190; r.run(g, 10); r.mm = 90; r.run(g, 5); r.mm = 8190; r.run(g, 40);
    CHECK(g.visits.items.size() == 2 && g.visits.items[1].secs >= 19 && g.visits.items[1].secs <= 20 && g.visits.items[1].mm == 90);
    r.mm = -1; r.run(g, 60); r.mm = 8190; r.run(g, 40); CHECK(g.visits.items.size() == 2);       // a silent sensor is no visit
    Genie g2(r); g2.begin(r.t);
    CHECK(g2.visits.items.size() == 2 && !g2.visits.items[0].thisBoot && g2.visits.items[0].mm == 120);
    Reply rep; CHECK(apiHandle(g2, false, "/api/visits", "", rep) && rep.body.find("\"v\":[[") != std::string::npos);
    CHECK(apiHandle(g2, true, "/api/visits", "do=clear", rep) && g2.visits.items.empty() && r.disk["visits"].empty()); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError();                      // the pin sensor gives no distance
    r.cat = true; r.run(g, 10); r.cat = false; r.run(g, 40);
    CHECK(g.visits.items.size() == 1 && g.visits.items[0].mm == -1); }
  { Rig r; r.disk["config"] = "catKind=2"; Genie g(r); g.begin(r.t); g.clearError();
    r.mm = 100; r.run(g, 10); CHECK(g.setConfig(parseForm("catKind=0")).empty() && g.visits.items.size() == 1); }  // sensor turned off mid-visit
  { VisitLog l; std::string s; for (int i = 0; i < 600; i++) s += std::to_string(1700000000 + i) + "|0|5|100|0\n";
    l.load(s); CHECK((int)l.items.size() == VisitLog::MAX && l.items.back().t == 1700000599);
    l.load("junk\n1|2|3|4|1\n"); CHECK(l.items.size() == 1 && l.items[0].cleaning && l.text() == "1|2|3|4|1\n"); }

  printf("%d checks, %d failed\n", checks, fails);
  return fails != 0;
}
