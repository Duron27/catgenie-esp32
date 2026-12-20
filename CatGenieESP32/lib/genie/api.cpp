#include "api.h"
#include <cstdlib>

Reply apiResult(const std::string &error) {
  Reply r;
  if (error.empty()) r.body = "{\"ok\":true}";
  else { r.code = 400; r.body = "{\"error\":" + jsonStr(error) + "}"; }
  return r;
}

static std::string command(Genie &g, Params &p) {
  auto &c = p["do"];
  bool on = p["on"] == "1";
  if (c == "start") return g.start(atoi(p["list"].c_str()));
  if (c == "stage") return g.startStage(atoi(p["stage"].c_str()), atoi(p["minutes"].c_str()));
  if (c == "stop") return g.stop();
  if (c == "off") { g.allOff(); return ""; }
  if (c == "clear") { g.clearError(); return ""; }
  if (c == "resume") return g.resume();
  if (c == "cancelResume") return g.cancelResume();
  if (c == "auto") return g.setAuto(on);
  if (c == "select") return g.setSelected(atoi(p["list"].c_str()));
  if (c == "lock") return g.setLocked(on);
  if (c == "childlock") return g.setChildLock(on);
  if (c == "ignorecat") { g.setIgnoreCat(on); return ""; }
  if (c == "service") return g.setService(on);
  if (c == "output") return g.serviceOutput(p["name"], p["action"]);
  return "Unknown command";
}

bool apiHandle(Genie &g, bool post, const std::string &path, const std::string &body, Reply &r) {
  if (path == "/api/status" && !post) { r.body = g.statusJson(); return true; }
  if (path == "/api/config") {
    if (post) r = apiResult(g.setConfig(parseForm(body)));
    else r.body = g.cfg.json();
    return true;
  }
  if (path == "/api/log") {
    if (post) { g.clearLog(); r = apiResult(""); } else r.body = g.logJson();
    return true;
  }
  if (path == "/api/visits") {
    if (post) { g.clearVisits(); r = apiResult(""); } else r.body = g.visitsJson();
    return true;
  }
  if (path == "/api/cmd" && post) { auto p = parseForm(body); r = apiResult(command(g, p)); return true; }
  const std::string t = "/api/tasklist/";
  if (path.compare(0, t.size(), t) == 0 && path.size() == t.size() + 1) {
    int slot = path.back() - '0';
    if (slot < 1 || slot > TASKLISTS) { r = apiResult("No such tasklist"); return true; }
    if (post) { auto p = parseForm(body); r = apiResult(p.count("text") ? g.saveTasklist(slot, p["text"]) : g.resetTasklist(slot)); }
    else {
      auto text = g.tasklistText(slot);
      auto l = parseTasklist(text);
      r.body = "{\"text\":" + jsonStr(text) + ",\"steps\":" + std::to_string(l.tasks.size()) +
               ",\"seconds\":" + std::to_string(l.seconds()) + ",\"error\":" + jsonStr(l.error) + "}";
    }
    return true;
  }
  return false;
}
