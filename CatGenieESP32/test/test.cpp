// Runs the real control code against the simulated machine. See Makefile.
#include "api.h"
#include "simplant.h"
#include <cstdio>

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

struct Rig : Hal {
  SimPlant p;
  bool cat = false;
  int minute = 12 * 60;
  std::map<std::string, std::string> disk;
  uint32_t t = 1000;
  uint32_t waterMs = 0, dryerMs = 0;
  int hotSwitch = 0, bothOn = 0, saves = 0;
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
  bool catSeen() override { return cat; }
  int minuteOfDay() override { return minute; }
  std::string load(const std::string &n) override { return disk[n]; }
  bool save(const std::string &n, const std::string &d) override { saves++; disk[n] = d; return true; }
  bool anyOn() { for (bool b : p.out) if (b) return true; return false; }
  void run(Genie &g, double s) {
    for (int i = 0; i < s * 50; i++) {
      t += 20; p.step(0.02);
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
    CHECK(r.waterMs > 90000 && r.dryerMs > 600000); }

  // --- faults
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.noWater = true; g.start(2); r.run(g, 5);
    CHECK(g.error() == ERR_FILL && !r.anyOn()); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); g.setConfig(parseForm("valveCheck=0")); r.p.noWater = true;
    g.start(2); r.run(g, 200); CHECK(g.error() == ERR_FILL && !r.anyOn() && r.waterMs < 120000); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.fuseBlown = true; g.start(3); r.run(g, 200);
    CHECK(g.error() == ERR_DRYER_FUSE && !r.anyOn() && r.dryerMs < 4000); }
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.drainBlocked = true; g.start(2); r.run(g, 3600);
    CHECK(g.error() == ERR_FILL && !r.anyOn()); }                                      // still full at the second fill
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); r.p.drainBlocked = true; r.p.level = 1; g.start(3); r.run(g, 3600);
    CHECK(g.error() == ERR_DRAIN && !r.anyOn()); }

  // --- stop raises the arm for 20 s then everything is off
  { Rig r; Genie g(r); g.begin(r.t); g.clearError(); g.start(1); r.run(g, 5);
    CHECK(r.p.out[OUT_SCOOP_DIR]); g.setChildLock(true); g.button();
    CHECK(!g.cleaning() && r.p.out[OUT_SCOOP] && !r.p.out[OUT_SCOOP_DIR] && !r.p.out[OUT_BOWL]);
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

  printf("%d checks, %d failed\n", checks, fails);
  return fails != 0;
}
