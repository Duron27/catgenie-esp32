// CatGenie controller: port of CATGenie.cpp and the state handling in CATControl.ino.
// Hardware independent; everything physical goes through Hal.
#pragma once
#include "tasklist.h"
#include "eventlog.h"
#include "visitlog.h"
#include <map>

struct Hal {
  virtual ~Hal() {}
  virtual void setOutput(Output o, bool on) = 0;
  virtual void pauseMs(uint32_t ms) = 0;        // relay settling time
  virtual int waterSensor() = 0;                // 0..1023, same scale as the original
  virtual bool waterValveOn() = 0;              // valve really has power
  virtual bool dryerOk() = 0;                   // heater thermal fuse intact
  virtual bool catSeen() = 0;                   // raw pin: true = signal high
  virtual int catDistance() { return -1; }      // VL53L0X in mm, large = nothing there, -1 = no answer
  // Sensor kinds from the settings, applied at start-up and on every change.
  virtual void sensorSetup(int catKind, bool catLow, bool probe) { (void)catKind; (void)catLow; (void)probe; }
  virtual int minuteOfDay() = 0;                // local time, -1 if unknown
  virtual int64_t epoch() { return 0; }         // seconds since 1970, 0 while the clock is not set
  virtual std::string load(const std::string &name) = 0;
  virtual bool save(const std::string &name, const std::string &data) = 0;
};

typedef std::map<std::string, std::string> Params;
Params parseForm(const std::string &body);      // a=b&c=d, URL encoded
std::string jsonStr(const std::string &s);      // quoted and escaped

// Without a cat sensor nothing starts by itself, only by hand.
enum CatKind { CAT_NONE = 0, CAT_PIN = 1, CAT_TOF = 2 };

struct Config {
  int catTask = 1;          // tasklist for automatic cleaning
  int powerTask = 0;        // after a power cut during wash/dry, 0 = none
  int catSeconds = 5;       // cat must stay this long
  int delayMin = 5;         // wait after the cat has left
  int forceHours = 18;      // clean anyway after this long, 0 = never
  int quiet1From = 0, quiet1To = 0, quiet2From = 0, quiet2To = 0;   // minute of day
  bool valveCheck = true;   // valve feedback is wired
  bool fuseCheck = true;    // dryer fuse sensor is wired
  int catKind = CAT_NONE;   // which cat sensor is fitted
  int catMm = 300;          // VL53L0X: anything closer than this is a cat
  bool catLow = false;      // cat sensor module pulls its output low for a cat
  bool probe = false;       // water sensor is a metal probe, not the original optical one
  bool resume = true;       // continue a cleaning that a power cut interrupted; powerTask is then unused
  int sensService = 350, sensFree = 580, sensFull = 850;
  std::string set(const Params &p);             // returns an error or ""; unchanged on error
  std::string text() const;                     // storable with parseForm
  std::string json() const;
};

enum Error {
  ERR_NONE = 0, ERR_SENSOR_DIRTY = 1, ERR_FILL = 2, ERR_DRAIN = 3, ERR_DRYER_FUSE = 4,
  ERR_NO_TASK = 5, ERR_TASK_INVALID = 6, ERR_LIMIT = 7, ERR_MANUAL = 11, ERR_MQTT = 12,
  ERR_POWER_UP = 99
};

// Log codes: errors 1 to 99 are the error codes above. Board errors and events:
enum LogCode {
  LOG_WIFI = 20,                                // Wi-Fi lost (written by the board code)
  LOG_WATER_CUT = 21,                           // water reached the probes and the valve was closed; detail: cleaning or test mode
  LOG_CLEAN_START = 101,                        // detail: program number, or "stage N"
  LOG_CLEAN_END = 102,                          // detail: minutes it ran
  LOG_RESTART = 201,                            // detail: reset reason number (an error when it was a crash)
  LOG_UPDATE = 203,                             // detail: version replaced
};

class Genie {
public:
  explicit Genie(Hal &h) : hal(h) {}
  void begin(uint32_t nowMs);
  void tick(uint32_t nowMs);                    // call at least every 20 ms or so

  // Each returns "" when accepted or a reason when refused.
  std::string start(int tasklist);              // 0 = the selected tasklist
  // One stage of program 1: 1 scoop, 2 wash, 3 dry. minutes shortens drying, 0 = all of it.
  std::string startStage(int stage, int minutes);
  std::string stop();                           // stop and raise the scoop arm
  // After a power cut mid-cleaning: drain, raise the arm, then redo the interrupted section.
  // Drying continues from where it was. Cancel only drains and raises the arm.
  std::string resume();
  std::string cancelResume();
  void allOff();                                // stop everything at once
  std::string setAuto(bool on);
  std::string setSelected(int tasklist);
  std::string setService(bool on);
  std::string serviceOutput(const std::string &what, const std::string &action);
  std::string setLocked(bool on);
  std::string setChildLock(bool on);
  void setIgnoreCat(bool on);                   // for testing: manual starts only, ends by itself
  void setError(int e);
  void clearError();
  std::string setConfig(const Params &p);
  std::string saveTasklist(int slot, const std::string &text);
  std::string resetTasklist(int slot);
  std::string tasklistText(int slot);
  void button();                                // physical START button

  std::string statusJson();
  std::string info();                           // same wording as the original MQTT message
  std::string mqttState();                      // original '@' separated format
  void mqttCommand(const std::string &msg);

  Config cfg;
  int error() const { return err; }
  bool cleaning() const { return state != 0; }
  bool output(Output o) const { return out[o]; }
  bool childLocked() const { return childLock; }
  bool inService() const { return service; }
  uint32_t changes = 0;                         // bumped when MQTT should publish
  // The log, kept in the file "log". note() adds to it and saves it.
  EventLog log;
  void note(char kind, int code, const std::string &detail = "");
  std::string logJson();
  void clearLog();
  // The cat's visits, kept in the file "visits". A visit ends once the cat has not been seen for
  // VISIT_GAP_MS, so moving about inside does not split it. Shorter than VISIT_MIN_S is noise.
  static constexpr uint32_t VISIT_GAP_MS = 30000, VISIT_MIN_S = 3;
  VisitLog visits;
  std::string visitsJson();
  void clearVisits();

private:
  Hal &hal;
  uint32_t now = 0, last100 = 0, last1s = 0;
  bool out[OUT_COUNT] = {};
  uint32_t outSince[OUT_COUNT] = {}, outMax[OUT_COUNT] = {};

  Tasklist prog;
  size_t ptr = 0;
  // Resuming after a power cut. The "resume" file holds where the running program was.
  std::vector<int> origin;                      // each step's place in the saved program, -1 for added steps
  std::vector<Section> secs;                    // sections of the saved program
  size_t dryAt = 0;                             // its first drying step
  int savedAt = -2;                             // last place written to the file
  uint32_t savedT = 0;
  bool resumeSaved = false;                     // the file exists
  struct Interrupted { int slot = 0, at = 0, stage = 0; std::string name; } intr;   // slot 0 = nothing to resume
  int state = 0;                                // 0 idle, 1 scooping, 2 washing, 3 drying
  int savedState = 0, running = 0;
  int stage = 0;                                // running only this stage, 0 = whole program
  uint32_t ranT = 0, limitT = 0;                // tenths of a second, limit 0 = none
  bool cleanAfter = false;                      // a full cleaning was due when the stage started
  int idleBefore = 0;
  int waitT = 0;                                // tenths of a second
  // Progress for the web page, in tenths of a second.
  uint32_t phaseT[4] = {}, stepT = 0, stepMax = 0;
  uint32_t drainT = 0;                          // pump time since water was last let in
  int waitWater = 0;                            // 1 covered, 2 free

  bool autoMode = false, locked = false, childLock = false, service = false, pending = false;
  int selected = 1, err = ERR_POWER_UP;
  int lockedS = 0, upS = 0, idleS = 0, dirtyS = 0, dryerS = 0;
  int ignoreS = 0;                              // seconds left of ignoring the cat sensor, never saved
  int startIn = 0;                              // seconds until automatic start
  bool catIn = false, catNow = false, catEver = false;
  int catDist = -1;                             // last VL53L0X distance
  uint32_t catSince = 0, catLast = 0, catEdge = 0;
  bool visitOn = false, visitClean = false;     // the visit being recorded
  uint32_t visitFrom = 0, visitSeen = 0;
  int visitMm = -1;
  void endVisit();
  int water = 0;
  // What the log last saw, so changes are written down once.
  int logErr = 0;
  bool logCleaning = false, clockKnown = false;
  uint32_t cleanFrom = 0, startMs = 0;
  void watchLog();

  void set(Output o, bool on, uint32_t maxS = 0);
  void motor(Output power, Output dir, int direction, uint32_t maxS = 0); // 0 stop, 1 bowl ccw / arm up, 2 bowl cw / arm down
  void everythingOff();
  void tick100();
  void tick1s();
  void trackCat();
  void exec(const Task &t);
  void finish(int e);
  void rememberState();
  void checkpoint();
  void saveResume(int slot, int at, int stage);
  void dropResume();
  std::string resumeRun(bool cleanupOnly);
  std::string launch(int tasklist);
  void run(const Tasklist &p, int tasklist, int firstState);
  void stageDone();
  void raiseArm();
  std::string notReady() const;
  bool quietTime();
  // The pump has run for a minute and the bowl still is not empty. Only a warning:
  // the program decides when to give up.
  bool slowDrain() const { return state && drainT >= 600 && water > cfg.sensFree; }
  bool catRecent() const { return catEver && now - catLast < 60000; }
  int remaining() const;
  void changed() { changes++; }
};

// Tasklists compiled into the firmware (defined in generated assets).
const char *builtinTasklist(int slot);
