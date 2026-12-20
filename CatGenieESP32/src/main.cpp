// CatGenie controller firmware for the LILYGO T-Relay-8.
#include <Arduino.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <Update.h>
#include <VL53L0X.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Wire.h>
#include <driver/rmt.h>
#include <esp_arduino_version.h>
#include <esp_freertos_hooks.h>
#include <esp_mac.h>
#include <esp_ota_ops.h>
#include <nvs.h>
#include <esp_sntp.h>
#include <esp_task_wdt.h>
#include "api.h"
#include "assets.h"
#include "improv.h"
#include "pins.h"
#ifdef BENCH_MODE
#include "simplant.h"
#endif

// ---------------------------------------------------------------- hardware

class BoardHal : public Hal {
public:
  bool idle = true;                                  // lets the water LED rest
#ifdef BENCH_MODE
  SimPlant plant;
#endif

  void relaysOff() {
    for (uint8_t p : RELAY_PIN) { digitalWrite(p, LOW); pinMode(p, OUTPUT); digitalWrite(p, LOW); }
  }

  void begin() {
    pinMode(PIN_WATER_LED, OUTPUT);
    pinMode(PIN_BUZZER, OUTPUT);
    pinMode(PIN_STATUS_LED, OUTPUT);
    pinMode(PIN_CAT_SENSOR, INPUT_PULLUP);
    pinMode(PIN_BUTTON, INPUT_PULLUP);
    pinMode(PIN_DRYER_FUSE, INPUT);                  // 35 and 36 need external pull-ups
    pinMode(PIN_VALVE_FEEDBACK, INPUT);
  }

  // Runs in its own low priority task, because a faulty I2C sensor can block for a while.
  // Only this task touches the cat LED and the I2C pins.
  void catSensorTask() {
    int active = CAT_NONE;
    bool ready = false;
    int a = 0, b = 0, n = 0;                         // the two readings before this one
    for (;;) {
      int want = kind;
      if (want != active) {
        if (active == CAT_PIN) stopCatLed();
        if (active == CAT_TOF) { Wire.end(); pinMode(PIN_TOF_SDA, INPUT); pinMode(PIN_BUZZER, OUTPUT); digitalWrite(PIN_BUZZER, LOW); }
        ready = false;
        active = want;
        buzzerFree = active != CAT_TOF;
        if (active == CAT_PIN) startCatLed();
        if (active == CAT_TOF) { Wire.begin(PIN_TOF_SDA, PIN_TOF_SCL, 400000); Wire.setTimeOut(20); }
      }
      if (active != CAT_TOF) { delay(100); continue; }
      if (!ready) {
        tof.setTimeout(200);
        ready = tof.init() && tof.setMeasurementTimingBudget(33000);
        n = 0;
        if (!ready) { delay(1000); continue; }
        tof.startContinuous(50);                     // a reading every 50 ms is plenty for a cat
      }
      // Sleep until the reading is ready. The library would ask the sensor nonstop, which kept
      // this task busy about 85% of the time.
      uint32_t askedAt = millis();
      bool timedOut = false;
      while (!(tof.readReg(VL53L0X::RESULT_INTERRUPT_STATUS) & 0x07)) {
        if (tof.last_status || millis() - askedAt > 200) { timedOut = true; break; }
        delay(5);
      }
      if (timedOut) { ready = false; continue; }
      int mm = tof.readRangeContinuousMillimeters();   // ready now, so this returns at once
      if (tof.timeoutOccurred() || tof.last_status || mm == 65535) { ready = false; continue; }
      // The middle of three readings, so one stray value does nothing.
      if (n >= 2) { tofMm = max(min(a, b), min(max(a, b), mm)); tofAt = millis(); tofSeen = true; } else n++;
      a = b; b = mm;
    }
  }
  bool buzzerOk() const { return buzzerFree; }

  // Feedback may come from an AC optocoupler that pulses at mains frequency,
  // so "low at some point in the last 100 ms" counts as on.
  void poll() {
    uint32_t t = millis();
    if (!digitalRead(PIN_DRYER_FUSE)) fuseLow = t;
    if (!digitalRead(PIN_VALVE_FEEDBACK)) valveLow = t;
#ifdef BENCH_MODE
    static uint32_t last = t;
    plant.step((t - last) / 1000.0);
    last = t;
#endif
  }

  void setOutput(Output o, bool on) override {
    digitalWrite(RELAY_PIN[o], on);
#ifdef BENCH_MODE
    plant.out[o] = on;
#endif
  }
  void pauseMs(uint32_t ms) override { delay(ms); }

#ifdef BENCH_MODE
  int waterSensor() override { return plant.sensor(); }
  bool waterValveOn() override { return plant.valveOn(); }
  bool dryerOk() override { return true; }
  bool catSeen() override { return false; }
  int catDistance() override { return 8190; }
#else
  // A metal probe gets power from the LED pin only while it is read, about a
  // millisecond at a time: steady DC corrodes the probe. Wired without a divider.
  int waterSensor() override {
    uint32_t mv = 0;
    if (probe) {
      digitalWrite(PIN_WATER_LED, HIGH);
      delayMicroseconds(300);
      for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(PIN_WATER_SENSOR);
      digitalWrite(PIN_WATER_LED, LOW);
    } else {
      if (!ledOn) { digitalWrite(PIN_WATER_LED, HIGH); ledOn = true; delay(50); smooth = -1; }
      for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(PIN_WATER_SENSOR);
    }
    // Same 0..1023 scale as the original 3.3 V, 10 bit converter.
    float v = min(1023.0f, mv / 8 * (probe ? 1.0f : WATER_DIVIDER) / 3300.0f * 1023.0f);
    smooth = smooth < 0 ? v : 0.8f * v + 0.2f * smooth;
    if (idle && ledOn) { digitalWrite(PIN_WATER_LED, LOW); ledOn = false; }
    return (int)smooth;
  }
  // A module that pulls low for a cat gets a pull-down, so an unplugged
  // sensor still reads as "cat present" and blocks cleaning.
  void sensorSetup(int catKind, bool catLow, bool isProbe) override {
    if (catKind != kind) { tofSeen = false; kind = catKind; }
    pinMode(PIN_CAT_SENSOR, catLow ? INPUT_PULLDOWN : INPUT_PULLUP);
    if (isProbe && !probe) { digitalWrite(PIN_WATER_LED, LOW); ledOn = false; smooth = -1; }
    probe = isProbe;
  }
  bool waterValveOn() override { return millis() - valveLow < 100; }
  bool dryerOk() override { return millis() - fuseLow < 100; }
  bool catSeen() override { return digitalRead(PIN_CAT_SENSOR); }
  int catDistance() override { return tofSeen && millis() - tofAt < 500 ? tofMm : -1; }
#endif

  int64_t epoch() override {
    time_t t = time(nullptr);
    return t < 1700000000 ? 0 : t;                   // not set by NTP yet
  }
  int minuteOfDay() override {
    time_t t = time(nullptr);
    if (t < 1700000000) return -1;                   // clock not set by NTP yet
    struct tm l;
    localtime_r(&t, &l);
    return l.tm_hour * 60 + l.tm_min;
  }

  std::string load(const std::string &name) override {
    auto path = "/" + name;
    if (!LittleFS.exists(path.c_str())) return "";
    File f = LittleFS.open(path.c_str(), "r");
    std::string s(f.size(), 0);
    s.resize(f.read((uint8_t *)&s[0], s.size()));
    return s;
  }
  // Written to a temporary file first, so a power cut cannot leave half a file.
  bool save(const std::string &name, const std::string &data) override {
    auto path = "/" + name;
    if (data.empty()) return !LittleFS.exists(path.c_str()) || LittleFS.remove(path.c_str());
    File f = LittleFS.open("/tmp", "w");
    if (!f) return false;
    bool ok = f.write((const uint8_t *)data.data(), data.size()) == data.size();
    f.close();
    return ok && LittleFS.rename("/tmp", path.c_str());
  }

private:
  bool ledOn = false, probe = false;
  float smooth = -1;
  VL53L0X tof;
  volatile int kind = CAT_NONE, tofMm = 0;
  volatile uint32_t tofAt = 0;
  volatile bool tofSeen = false, buzzerFree = true;
  uint32_t fuseLow = 0x80000000, valveLow = 0x80000000;

  // Six pulses at 34.5 kHz, then a pause, repeated by hardware without any CPU time.
  void startCatLed() {
    rmt_config_t c = RMT_DEFAULT_CONFIG_TX((gpio_num_t)PIN_CAT_LED, RMT_CHANNEL_0);
    c.clk_div = 8;                                   // 0.1 us per tick
    c.tx_config.loop_en = true;
    c.tx_config.idle_level = RMT_IDLE_LEVEL_LOW;
    static rmt_item32_t burst[6];
    for (int i = 0; i < 6; i++) {
      burst[i].level0 = 1; burst[i].duration0 = 145;
      burst[i].level1 = 0; burst[i].duration1 = i < 5 ? 145 : 145 + 870;
    }
    ESP_ERROR_CHECK(rmt_config(&c));
    ESP_ERROR_CHECK(rmt_driver_install(c.channel, 0, 0));
    ESP_ERROR_CHECK(rmt_write_items(c.channel, burst, 6, false));
  }
  void stopCatLed() {
    rmt_tx_stop(RMT_CHANNEL_0);
    rmt_driver_uninstall(RMT_CHANNEL_0);
    gpio_reset_pin((gpio_num_t)PIN_CAT_LED);
    pinMode(PIN_CAT_LED, INPUT);
  }
};

static BoardHal hal;
static Genie genie(hal);
static SemaphoreHandle_t genieMutex;
struct Lock {
  Lock() { xSemaphoreTake(genieMutex, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(genieMutex); }
};

static volatile bool apOn = false;                   // the setup network is showing
static bool bleOn = false;                           // Bluetooth setup is on

// Status light: solid while all is well, flashing when something needs attention.
static void panel() {
  static uint32_t pressed = 0, beepUntil = 0;
  static bool down = false, wasCleaning = false;
  static int lastErr = ERR_POWER_UP;
  uint32_t t = millis();
  bool d = !digitalRead(PIN_BUTTON);
  if (d != down) {
    down = d;
    if (d) pressed = t;
    else if (t - pressed >= 50) genie.button();
  }
  int e = genie.error();
  if (genie.cleaning() && !wasCleaning) beepUntil = t + 500;
  if (e != lastErr && e > ERR_SENSOR_DIRTY) beepUntil = t + 3000;
  if (!e && lastErr) beepUntil = t;
  wasCleaning = genie.cleaning();
  lastErr = e;
  if (hal.buzzerOk()) digitalWrite(PIN_BUZZER, (int32_t)(beepUntil - t) > 0);
  bool attention = e || apOn;
  digitalWrite(PIN_STATUS_LED, attention && t / 500 % 2);  // LOW = lit
}

// Diagnostics, shown in /api/system: where the control task is and how often it ran.
static volatile uint32_t ctlLoops = 0, ctlAt = 0;
static volatile uint8_t ctlStep = 0;   // 1 lock, 2 poll, 3 tick, 4 panel, 5 sleep

static void catSensorTask(void *) { hal.catSensorTask(); }

// Cleaning runs in its own task, so a slow network can never delay it. If the task
// ever hangs, the watchdog restarts the board, which opens every relay.
static void controlTask(void *) {
  esp_task_wdt_add(nullptr);
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    ctlStep = 1;
    {
      Lock l;
      ctlStep = 2;
      hal.poll();
      hal.idle = !genie.cleaning();
      ctlStep = 3;
      genie.tick(millis());
      ctlStep = 4;
      panel();
    }
    ctlLoops++;
    ctlAt = millis();
    esp_task_wdt_reset();
    ctlStep = 5;
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(10));
    if (xTaskGetTickCount() - wake > 100) wake = xTaskGetTickCount();
  }
}

// ---------------------------------------------------------------- network

static Preferences prefs;
static WebServer web(80);
static WiFiClient net;
static PubSubClient mqtt(net);
static String mqttHost, mqttSub, mqttPub;
static bool updateOk = false;
static uint32_t restartAt = 0;
static volatile time_t lastSync = 0;                 // when an internet time server last set the clock

struct Setting { const char *key, *fallback; size_t max; bool secret; };
static const Setting SETTINGS[] = {
  {"ssid", "", 32, false}, {"pass", "", 63, true},
  {"tz", "EST5EDT,M3.2.0,M11.1.0", 60, false},
  {"mqttHost", "", 60, false}, {"mqttPort", "1883", 5, false}, {"mqttUser", "", 60, false}, {"mqttPass", "", 60, true},
  {"mqttPub", "/home/openhab/cat", 60, false}, {"mqttSub", "/home/cat", 60, false},
};
static String setting(const char *key) {
  for (auto &s : SETTINGS) if (!strcmp(s.key, key)) return prefs.isKey(key) ? prefs.getString(key) : String(s.fallback);
  return "";
}

static void reply(const Reply &r) {
  web.sendHeader("Cache-Control", "no-store");
  web.send(r.code, r.type.c_str(), r.body.c_str());
}

// Other websites cannot send this header, so they cannot operate the machine through a visitor's browser.
static bool postAllowed() { return web.header("X-CatGenie") == "1"; }

static void systemGet() {
  Reply r;
  r.body = "{";
  for (auto &s : SETTINGS)
    if (!s.secret) r.body += jsonStr(s.key) + ":" + jsonStr(setting(s.key).c_str()) + ",";
  r.body += "\"ip\":" + jsonStr(WiFi.localIP().toString().c_str()) + ",\"rssi\":" + std::to_string(WiFi.RSSI()) +
            ",\"ap\":" + (apOn ? "true" : "false") + ",\"ble\":" + (bleOn ? "true" : "false") + ",\"mqttOk\":" + (mqtt.connected() ? "true" : "false") +
            ",\"timeSync\":" + std::to_string(lastSync ? (long)(time(nullptr) - lastSync) : -1L) +
            ",\"version\":" + jsonStr(FW_VERSION) +
            ",\"diag\":{\"uptime\":" + std::to_string(millis() / 1000) + ",\"loops\":" + std::to_string(ctlLoops) +
            ",\"loopAgoMs\":" + std::to_string(millis() - ctlAt) + ",\"step\":" + std::to_string(ctlStep) +
            ",\"reset\":" + std::to_string((int)esp_reset_reason()) + ",\"heap\":" + std::to_string(ESP.getFreeHeap()) + "}}";
  reply(r);
}

// ---------------------------------------------------------------- board information

// Processor use. Every 1 ms tick each core notes which task it is running and, when that is
// the main loop, what the loop is doing. Every 2 s the counts become percentages.
// Tasks are named from inside the tick while they run: a task that has since ended keeps
// its row, and its handle is never used again, so nothing reads freed memory.
enum LoopAct : uint8_t { ACT_OTHER, ACT_WEB, ACT_WIFI, ACT_BLE, ACT_MQTT, ACT_COUNT };
static const char *const ACT_NAMES[ACT_COUNT] = {"Housekeeping", "Web page", "Wi-Fi check", "Bluetooth setup", "MQTT"};
constexpr int MAX_SEEN = 24, MAX_PATHS = 16;
struct Seen { TaskHandle_t h; uint32_t ticks; char name[16]; uint8_t prio; };
static Seen seen[2][MAX_SEEN];
static volatile uint8_t seenN[2];
static volatile uint8_t loopAct = ACT_OTHER;
static volatile int8_t loopPath = -1;                // web address being answered, index into pathName
static volatile uint32_t tickAll[2], tickBusy[2], actTicks[ACT_COUNT], pathTicks[MAX_PATHS];
static TaskHandle_t idleTask[2], loopHandle, controlHandle, catHandle;

static void IRAM_ATTR sample(int c) {
  tickAll[c]++;
  TaskHandle_t t = xTaskGetCurrentTaskHandleForCPU(c);
  if (t != idleTask[c]) tickBusy[c]++;
  if (t == loopHandle) {
    actTicks[loopAct]++;
    int8_t p = loopPath;
    if (loopAct == ACT_WEB && p >= 0) pathTicks[p]++;
  }
  Seen *s = seen[c];
  int n = seenN[c];
  for (int i = 0; i < n; i++) if (s[i].h == t) { s[i].ticks++; return; }
  if (n == MAX_SEEN) return;
  const char *name = pcTaskGetName(t);
  int k = 0;
  for (; name && name[k] && k < 15; k++) s[n].name[k] = name[k];
  s[n].name[k] = 0;
  s[n].prio = uxTaskPriorityGetFromISR(t);
  s[n].h = t;
  s[n].ticks = 1;
  seenN[c] = n + 1;                                  // only now visible to the reader
}
static void IRAM_ATTR tick0() { sample(0); }
static void IRAM_ATTR tick1() { sample(1); }
static void cpuStart() {
  for (int c = 0; c < 2; c++) idleTask[c] = xTaskGetIdleTaskHandleForCPU(c);
  loopHandle = xTaskGetCurrentTaskHandle();          // setup() runs in the loop task
  esp_register_freertos_tick_hook_for_cpu(tick0, 0);
  esp_register_freertos_tick_hook_for_cpu(tick1, 1);
}

// Web addresses get a row each; the last row collects the rest.
static char pathName[MAX_PATHS][24];
static int pathN = 0;
static int8_t pathIndex(const char *p) {
  for (int i = 0; i < pathN; i++) if (!strncmp(pathName[i], p, sizeof pathName[i] - 1)) return i;
  if (pathN < MAX_PATHS - 1) { strlcpy(pathName[pathN], p, sizeof pathName[0]); return pathN++; }
  strlcpy(pathName[MAX_PATHS - 1], "other addresses", sizeof pathName[0]);
  pathN = MAX_PATHS;
  return MAX_PATHS - 1;
}

// One line of the process list: use in the last 2 s and the highest seen, in tenths of a percent of one core.
struct Use { uint32_t last = 0; uint16_t now = 0, peak = 0; uint32_t peakAt = 0; };
static void account(Use &u, uint32_t ticks, uint32_t window) {
  uint32_t d = ticks - u.last;
  u.last = ticks;
  u.now = window ? std::min<uint32_t>(1000, 1000ull * d / window) : 0;
  if (u.now >= u.peak) { u.peak = u.now; u.peakAt = millis(); }
}
struct Proc { TaskHandle_t h; const char *name; uint8_t prio, cores; Use use[2]; uint16_t now, peak; uint32_t peakAt; };
static Proc procs[2 * MAX_SEEN];
static int procN = 0;
static Use actUse[ACT_COUNT], pathUse[MAX_PATHS];
static uint8_t cpuUse[2];                            // percent over the last 2 s

static void cpuLoop() {
  static uint32_t at = 0, all[2], busy[2], window[2];
  if (millis() - at < 2000) return;
  at = millis();
  for (int c = 0; c < 2; c++) {
    uint32_t a = tickAll[c], b = tickBusy[c];
    window[c] = a - all[c];
    if (window[c]) cpuUse[c] = 100 * (b - busy[c]) / window[c];
    all[c] = a; busy[c] = b;
  }
  for (int c = 0; c < 2; c++)
    for (int i = 0, n = seenN[c]; i < n; i++) {
      Seen &s = seen[c][i];
      int k = 0;
      while (k < procN && procs[k].h != s.h) k++;
      if (k == procN) { procs[k] = Proc{s.h, s.name, s.prio, 0, {}, 0, 0, 0}; procN++; }
      procs[k].cores |= 1 << c;
      account(procs[k].use[c], *(volatile uint32_t *)&s.ticks, window[c]);
    }
  for (int k = 0; k < procN; k++) {
    Proc &p = procs[k];
    p.now = std::min(1000, p.use[0].now + p.use[1].now);
    if (p.now >= p.peak) { p.peak = p.now; p.peakAt = millis(); }
  }
  for (int a = 0; a < ACT_COUNT; a++) account(actUse[a], actTicks[a], window[1]);
  for (int i = 0; i < pathN; i++) account(pathUse[i], pathTicks[i], window[1]);
}

static std::string useJson(const char *name, const Use &u) {
  return "{\"n\":" + jsonStr(name) + ",\"u\":" + std::to_string(u.now) + ",\"m\":" + std::to_string(u.peak) +
         ",\"a\":" + std::to_string((millis() - u.peakAt) / 1000) + "}";
}
static std::string procsJson() {
  std::string j = "\"procs\":[";
  for (int k = 0; k < procN; k++) {
    Proc &p = procs[k];
    // Spare stack only for our own tasks, which never end.
    TaskHandle_t own = p.h == loopHandle || p.h == controlHandle || p.h == catHandle ? p.h : nullptr;
    j += std::string(k ? "," : "") + "{\"n\":" + jsonStr(p.name) + ",\"c\":" + std::to_string(p.cores) +
         ",\"p\":" + std::to_string(p.prio) + ",\"u\":" + std::to_string(p.now) + ",\"m\":" + std::to_string(p.peak) +
         ",\"a\":" + std::to_string((millis() - p.peakAt) / 1000) + ",\"idle\":" + (p.h == idleTask[0] || p.h == idleTask[1] ? "1" : "0") +
         ",\"main\":" + (p.h == loopHandle ? "1" : "0") + ",\"s\":" + std::to_string(own ? (long)uxTaskGetStackHighWaterMark(own) : -1L) + "}";
  }
  j += "],\"loop\":[";
  for (int a = 0; a < ACT_COUNT; a++) j += (a ? "," : "") + useJson(ACT_NAMES[a], actUse[a]);
  j += "],\"paths\":[";
  for (int i = 0; i < pathN; i++) j += (i ? "," : "") + useJson(pathName[i], pathUse[i]);
  return j + "]";
}

static std::string macStr(esp_mac_type_t type) {
  uint8_t m[6];
  char s[18];
  esp_read_mac(m, type);
  snprintf(s, sizeof s, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return s;
}

// Measuring the firmware reads all of it from flash, about half a second, so it is done once.
static uint32_t sketchSize() {
  static uint32_t size = ESP.getSketchSize();
  return size;
}

static void boardGet() {
  std::string j = "{";
  auto num = [&](const char *k, long long v) { j += jsonStr(k) + ":" + std::to_string(v) + ","; };
  auto str = [&](const char *k, const std::string &v) { j += jsonStr(k) + ":" + jsonStr(v) + ","; };
  auto ip = [&](const char *k, IPAddress a) { str(k, a.toString().c_str()); };
  str("chip", ESP.getChipModel()); num("chipRev", ESP.getChipRevision()); num("cores", ESP.getChipCores());
  num("mhz", ESP.getCpuFreqMHz()); num("cpu0", cpuUse[0]); num("cpu1", cpuUse[1]);
  num("tasks", uxTaskGetNumberOfTasks());
  // Inputs for the board picture. Relay states come from /api/status.
  num("valveFb", hal.waterValveOn()); num("fuseOk", hal.dryerOk()); num("button", !digitalRead(PIN_BUTTON));
  num("ledFlash", genie.error() != 0 || apOn);
  { Lock l; num("logChanges", genie.log.changes); }
  j += procsJson() + ",";
  num("stackControl", uxTaskGetStackHighWaterMark(controlHandle));
  num("stackCat", uxTaskGetStackHighWaterMark(catHandle));
  num("stackLoop", uxTaskGetStackHighWaterMark(nullptr));
  num("heapSize", ESP.getHeapSize()); num("heapFree", ESP.getFreeHeap());
  num("heapMin", ESP.getMinFreeHeap()); num("heapBlock", ESP.getMaxAllocHeap()); num("psram", ESP.getPsramSize());
  num("flashSize", ESP.getFlashChipSize()); num("flashMhz", ESP.getFlashChipSpeed() / 1000000);
  auto *part = esp_ota_get_running_partition();
  str("appPart", part ? part->label : ""); num("appSlot", part ? part->size : 0); num("appUsed", sketchSize());
  num("fsSize", LittleFS.totalBytes()); num("fsUsed", LittleFS.usedBytes());
  nvs_stats_t nvs{};
  nvs_get_stats(nullptr, &nvs);
  num("nvsUsed", nvs.used_entries); num("nvsSize", nvs.total_entries);
  num("uptime", esp_timer_get_time() / 1000000); num("reset", esp_reset_reason());
  str("version", FW_VERSION); str("built", __DATE__ " " __TIME__); str("sdk", ESP.getSdkVersion());
  char core[16];
  snprintf(core, sizeof core, "%d.%d.%d", ESP_ARDUINO_VERSION_MAJOR, ESP_ARDUINO_VERSION_MINOR, ESP_ARDUINO_VERSION_PATCH);
  str("core", core);
  bool up = WiFi.status() == WL_CONNECTED;
  num("wifiUp", up); str("ssid", up ? WiFi.SSID().c_str() : ""); str("bssid", up ? WiFi.BSSIDstr().c_str() : "");
  num("channel", up ? WiFi.channel() : 0); num("rssi", up ? WiFi.RSSI() : 0);
  ip("ip", WiFi.localIP()); ip("mask", WiFi.subnetMask()); ip("gateway", WiFi.gatewayIP()); ip("dns", WiFi.dnsIP());
  str("hostname", WiFi.getHostname() ? WiFi.getHostname() : ""); str("mac", macStr(ESP_MAC_WIFI_STA)); str("btMac", macStr(ESP_MAC_BT));
  num("ap", apOn); num("apClients", apOn ? WiFi.softAPgetStationNum() : 0); num("ble", bleOn);
  num("mqtt", mqtt.connected());
  num("timeSync", lastSync ? (long)(time(nullptr) - lastSync) : -1L);
  j.back() = '}';
  Reply r;
  r.body = j;
  reply(r);
}

static std::string systemSet(Params p) {
  for (auto &s : SETTINGS) if (p.count(s.key) && p[s.key].size() > s.max) return std::string(s.key) + " is too long";
  if (p.count("pass") && p["pass"].size() < 8) return "Wi-Fi password needs at least 8 characters";
  if (p.count("mqttPort") && (atoi(p["mqttPort"].c_str()) < 1 || atoi(p["mqttPort"].c_str()) > 65535)) return "MQTT port is not valid";
  { Lock l; if (genie.cleaning()) return "Wait until cleaning has finished"; genie.allOff(); }
  for (auto &s : SETTINGS) if (p.count(s.key)) prefs.putString(s.key, p[s.key].c_str());
  restartAt = millis() + 1000;
  return "";
}

static void handle() {
  bool post = web.method() == HTTP_POST;
  std::string path = web.uri().c_str(), body = post ? web.arg("plain").c_str() : "";
  loopPath = pathIndex(path.c_str());
  if (post && !postAllowed()) return reply(apiResult("Request refused"));
  if (path == "/api/system") { if (post) reply(apiResult(systemSet(parseForm(body)))); else systemGet(); return; }
  if (path == "/api/board" && !post) return boardGet();
  Reply r;
  bool found;
  { Lock l; found = apiHandle(genie, post, path, body, r); }
  if (found) return reply(r);
  if (path == "/") path = "/index.html";
  for (int i = 0; i < ASSET_COUNT; i++)
    if (path == ASSETS[i].path) {
      web.sendHeader("Content-Encoding", "gzip");
      web.sendHeader("Cache-Control", "no-cache");
      return web.send_P(200, ASSETS[i].type, (const char *)ASSETS[i].data, ASSETS[i].size);
    }
  web.send(404, "text/plain", "Not found");
}

static void uploadChunk() {
  HTTPUpload &u = web.upload();
  loopPath = pathIndex("/api/update");
  if (u.status == UPLOAD_FILE_START) {
    updateOk = false;
    if (!postAllowed()) return;
    { Lock l; if (genie.cleaning()) return; genie.allOff(); }
    updateOk = Update.begin(UPDATE_SIZE_UNKNOWN);
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (updateOk && Update.write(u.buf, u.currentSize) != u.currentSize) { updateOk = false; Update.abort(); }
  } else if (u.status == UPLOAD_FILE_END) {
    if (updateOk) updateOk = Update.end(true);
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    if (updateOk) Update.abort();
    updateOk = false;
  }
}
static void uploadDone() {
  if (updateOk) { restartAt = millis() + 1000; Lock l; genie.note('i', LOG_UPDATE, "replaced " FW_VERSION); }
  reply(apiResult(updateOk ? "" : "Update failed. Check the file, and that no cleaning is running."));
}

static void mqttMessage(char *, uint8_t *data, unsigned len) {
  Lock l;
  genie.mqttCommand(std::string((char *)data, len));
}

static void mqttLoop() {
  static uint32_t lastTry = 0, lastSent = 0, lastChange = 0;
  if (!mqttHost.length() || WiFi.status() != WL_CONNECTED) return;
  if (!mqtt.connected()) {
    if (lastTry && millis() - lastTry < 30000) return;
    lastTry = millis();
    auto user = setting("mqttUser"), pass = setting("mqttPass");
    String id = "catgenie-" + String((uint32_t)ESP.getEfuseMac(), HEX);
    if (!(user.length() ? mqtt.connect(id.c_str(), user.c_str(), pass.c_str()) : mqtt.connect(id.c_str()))) return;
    mqtt.subscribe(mqttSub.c_str());
    lastSent = 0;
  }
  mqtt.loop();
  std::string msg;
  {
    Lock l;
    if (lastSent && genie.changes == lastChange && millis() - lastSent < 60000) return;
    lastChange = genie.changes;
    msg = genie.mqttState();
  }
  lastSent = millis();
  mqtt.publish(mqttPub.c_str(), msg.c_str());
}

// A private setup network appears when there is no Wi-Fi configured, or none for 3 minutes.
// Its random password is stored on the board and printed on the serial port.
static void wifiLoop() {
  static uint32_t lastOk = 0;
  bool up = WiFi.status() == WL_CONNECTED;
  if (up) lastOk = millis();
  // Short drops happen; one that lasts 30 s is written down, and so is its end.
  static bool everUp = false, logged = false;
  if (up) everUp = true;
  if (everUp && !up && !logged && millis() - lastOk > 30000) { logged = true; Lock l; genie.note('e', LOG_WIFI); }
  if (up && logged) { logged = false; Lock l; genie.note('c', LOG_WIFI); }
  // Reading the settings store takes a while, and this runs about 500 times a second: only read it when it matters.
  bool configured = !up && !apOn && setting("ssid").length();
  if (!apOn && !up && (!configured || millis() - lastOk > 180000)) {
    if (!prefs.isKey("apPass")) {
      static const char CHARS[] = "abcdefghjkmnpqrstuvwxyz23456789";
      String p;
      for (int i = 0; i < 10; i++) p += CHARS[esp_random() % (sizeof CHARS - 1)];
      prefs.putString("apPass", p);
    }
    WiFi.mode(configured ? WIFI_AP_STA : WIFI_AP);
    WiFi.softAP("CatGenie-Setup", prefs.getString("apPass").c_str());
    apOn = true;
    Serial.printf("\nSetup network: CatGenie-Setup  password: %s  page: http://192.168.4.1\n", prefs.getString("apPass").c_str());
  } else if (apOn && up) {
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    apOn = false;
  }
}

// ---------------------------------------------------------------- Bluetooth setup

// Improv Wi-Fi over Bluetooth, on whenever the setup network is. Phones and computers set
// the Wi-Fi with https://www.improv-wifi.com (Chrome or Edge) or Home Assistant.
// Like the standard allows, it asks for no button press: anyone in range can use it while it is on.
static const char *IMPROV_SVC = "00467768-6228-2272-4663-277478268000";
static const char *improvUuid(char last) {
  static char u[37];
  strcpy(u, IMPROV_SVC);
  u[35] = last;
  return u;
}
static NimBLECharacteristic *bleState, *bleError, *bleResult;
static portMUX_TYPE bleMux = portMUX_INITIALIZER_UNLOCKED;
static std::string blePacket;                        // written by the Bluetooth task, read by loop()
static bool blePending = false;

struct ImprovWrite : NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c) override {
    std::string v = c->getValue();
    portENTER_CRITICAL(&bleMux);
    if (!blePending) { blePacket = v; blePending = true; }
    portEXIT_CRITICAL(&bleMux);
  }
};

static void bleAdvertise(uint8_t state) {
  NimBLEAdvertisementData ad, scan;
  ad.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
  ad.setCompleteServices(NimBLEUUID(IMPROV_SVC));
  const char data[6] = {(char)state, 0, 0, 0, 0, 0};          // state, capabilities (none), reserved
  ad.setServiceData(NimBLEUUID((uint16_t)0x4677), std::string(data, 6));
  scan.setName("CatGenie");
  auto *a = NimBLEDevice::getAdvertising();
  bool was = a->isAdvertising();
  if (was) a->stop();
  a->setAdvertisementData(ad);
  a->setScanResponseData(scan);
  if (was) a->start();
}

static void bleSetState(uint8_t s) {
  bleState->setValue(&s, 1);
  bleState->notify();
  bleAdvertise(s);
}
static void bleSetError(uint8_t e) {
  bleError->setValue(&e, 1);
  bleError->notify();
}
static void bleSendResult(const std::string &r) {
  bleResult->setValue((const uint8_t *)r.data(), r.size());
  bleResult->notify();
}

static void bleStart() {
  NimBLEDevice::init("CatGenie");
  auto *server = NimBLEDevice::createServer();
  auto *svc = server->createService(IMPROV_SVC);
  uint8_t zero = 0, authorized = improv::AUTHORIZED;
  svc->createCharacteristic(improvUuid('5'), NIMBLE_PROPERTY::READ)->setValue(&zero, 1);   // no identify
  bleState = svc->createCharacteristic(improvUuid('1'), NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  bleError = svc->createCharacteristic(improvUuid('2'), NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  svc->createCharacteristic(improvUuid('3'), NIMBLE_PROPERTY::WRITE)->setCallbacks(new ImprovWrite);
  bleResult = svc->createCharacteristic(improvUuid('4'), NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  bleState->setValue(&authorized, 1);
  bleError->setValue(&zero, 1);
  svc->start();
  bleAdvertise(improv::AUTHORIZED);
  NimBLEDevice::getAdvertising()->start();
  bleOn = true;
  Serial.println("Bluetooth setup is on");
}

static void bleStop() {
  NimBLEDevice::deinit(true);                        // gives its memory back
  bleOn = false;
  blePending = false;
  Serial.println("Bluetooth setup is off");
}

// Tries the new network while the setup network keeps running. Saves it only if it works.
static void bleLoop() {
  static bool trying = false, holding = false;
  static uint32_t since = 0;
  static String ssid, pass;
  if (!bleOn) { if (apOn) bleStart(); return; }

  if (trying) {
    if (WiFi.status() == WL_CONNECTED) {
      prefs.putString("ssid", ssid);
      prefs.putString("pass", pass);
      trying = false;
      bleSetState(improv::PROVISIONED);
      bleSendResult(improv::result(improv::WIFI, {std::string("http://") + WiFi.localIP().toString().c_str()}));
      Serial.printf("Bluetooth setup joined %s\n", ssid.c_str());
      holding = true;                                // lets the phone read the result
      since = millis();
    } else if (millis() - since > 20000) {
      trying = false;
      bleSetError(improv::NO_CONNECT);
      bleSetState(improv::AUTHORIZED);
      auto old = setting("ssid");
      if (old.length()) WiFi.begin(old.c_str(), setting("pass").c_str());
      else { WiFi.disconnect(); WiFi.mode(WIFI_AP); }
    }
    return;
  }
  if (holding && millis() - since < 3000) return;
  holding = false;
  if (!apOn) return bleStop();

  std::string packet;
  portENTER_CRITICAL(&bleMux);
  bool got = blePending;
  if (got) { packet.swap(blePacket); blePending = false; }
  portEXIT_CRITICAL(&bleMux);
  if (!got) return;
  auto req = improv::parse((const uint8_t *)packet.data(), packet.size());
  if (req.error) return bleSetError(req.error);
  if (req.command == improv::DEVICE_INFO) {
    bleSetError(improv::NONE);
    return bleSendResult(improv::result(improv::DEVICE_INFO, {"CatGenie", FW_VERSION, "ESP32", "catgenie"}));
  }
  { Lock l; if (genie.cleaning()) return bleSetError(improv::UNKNOWN); }
  ssid = req.ssid.c_str();
  pass = req.pass.c_str();
  bleSetError(improv::NONE);
  bleSetState(improv::PROVISIONING);
  WiFi.mode(WIFI_AP_STA);
  WiFi.disconnect();
  WiFi.begin(ssid.c_str(), pass.c_str());
  trying = true;
  since = millis();
}

void setup() {
  hal.relaysOff();                                   // before anything else
  Serial.begin(115200);
  hal.begin();
  if (!LittleFS.begin(true)) Serial.println("Storage failed, using built-in settings");
  prefs.begin("system");
  genieMutex = xSemaphoreCreateMutex();
  genie.begin(millis());
  genie.log.onAdd = [](const LogEntry &e) { Serial.printf("log %c %d %s\n", e.kind, e.code, e.detail.c_str()); };
  {
    // A crash, watchdog or power dip is an error; switching on, the reset button or an update is not.
    esp_reset_reason_t r = esp_reset_reason();
    bool bad = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT || r == ESP_RST_BROWNOUT;
    genie.note(bad ? 'e' : 'i', LOG_RESTART, std::to_string((int)r));
  }
  esp_task_wdt_init(8, true);
  xTaskCreatePinnedToCore(controlTask, "control", 12288, nullptr, 5, &controlHandle, 1);
  xTaskCreatePinnedToCore(catSensorTask, "cat", 4096, nullptr, 1, &catHandle, 1);
  cpuStart();

  prefs.remove("admin");                             // the page password of 2.4.0 and before
  mqttHost = setting("mqttHost"); mqttSub = setting("mqttSub"); mqttPub = setting("mqttPub");
  WiFi.persistent(false);
  WiFi.setHostname("catgenie");
  WiFi.setAutoReconnect(true);
  if (setting("ssid").length()) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(setting("ssid").c_str(), setting("pass").c_str());
  }
  wifiLoop();
  MDNS.begin("catgenie");
  MDNS.addService("http", "tcp", 80);
  sntp_set_time_sync_notification_cb([](timeval *) { lastSync = time(nullptr); });
  configTzTime(setting("tz").c_str(), "pool.ntp.org", "time.cloudflare.com", "time.nist.gov");

  mqtt.setBufferSize(256);
  mqtt.setSocketTimeout(3);
  mqtt.setServer(mqttHost.c_str(), setting("mqttPort").toInt());
  mqtt.setCallback(mqttMessage);

  static const char *HEADERS[] = {"X-CatGenie"};
  web.collectHeaders(HEADERS, 1);
  web.on("/api/update", HTTP_POST, uploadDone, uploadChunk);
  web.onNotFound(handle);
  web.begin();
}

void loop() {
  loopAct = ACT_WIFI; wifiLoop();
  loopAct = ACT_BLE; bleLoop();
  loopAct = ACT_OTHER; cpuLoop();
  loopAct = ACT_WEB; web.handleClient(); loopPath = -1;
  loopAct = ACT_MQTT; mqttLoop();
  loopAct = ACT_OTHER;
  if (restartAt && (int32_t)(millis() - restartAt) >= 0) { { Lock l; genie.allOff(); } ESP.restart(); }
  delay(2);
}
