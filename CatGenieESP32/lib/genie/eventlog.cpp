#include "eventlog.h"
#include <cstdio>
#include <cstdlib>

static std::string clean(const std::string &s) {
  std::string o;
  for (char c : s) o += c == '|' || c == '\n' || c == '\r' ? ' ' : c;
  return o.substr(0, EventLog::MAX_DETAIL);
}

static std::string quote(const std::string &s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
    else if (c < 0x20) o += ' ';
    else o += (char)c;
  }
  return o + "\"";
}

// One line each: t|up|kind|code|detail
void EventLog::load(const std::string &text) {
  items.clear();
  changes++;
  if (text.size() > MAX_FILE) return;               // not ours, or damaged: start afresh
  size_t a = 0;
  while (a < text.size()) {
    size_t b = text.find('\n', a);
    if (b == std::string::npos) b = text.size();
    std::string line = text.substr(a, b - a);
    a = b + 1;
    size_t p[4], at = 0;
    bool ok = true;
    for (int i = 0; i < 4 && ok; i++) { p[i] = line.find('|', at); ok = p[i] != std::string::npos; at = p[i] + 1; }
    if (!ok) continue;
    LogEntry e;
    e.t = strtoll(line.c_str(), nullptr, 10);
    e.up = strtoul(line.c_str() + p[0] + 1, nullptr, 10);
    e.kind = line[p[1] + 1];
    e.code = atoi(line.c_str() + p[2] + 1);
    e.detail = clean(line.substr(p[3] + 1));
    if (e.kind != 'e' && e.kind != 'c' && e.kind != 'i') continue;
    items.push_back(e);
    trim(e.kind == 'i');
  }
}

// Drops the oldest of a group that is over its limit.
void EventLog::trim(bool events) {
  int n = 0;
  for (auto &x : items) n += (x.kind == 'i') == events;
  for (auto it = items.begin(); n > (events ? MAX_EVENTS : MAX_ERRORS) && it != items.end();)
    if ((it->kind == 'i') == events) { it = items.erase(it); n--; } else ++it;
}

std::string EventLog::text() const {
  std::string s;
  char b[48];
  for (auto &e : items) {
    snprintf(b, sizeof b, "%lld|%lu|%c|%d|", (long long)e.t, (unsigned long)e.up, e.kind, e.code);
    s += b + e.detail + "\n";
  }
  return s;
}

void EventLog::add(int64_t t, uint32_t up, char kind, int code, const std::string &detail) {
  LogEntry e;
  e.t = t; e.up = up; e.kind = kind; e.code = code; e.detail = clean(detail); e.thisBoot = true;
  items.push_back(e);
  trim(kind == 'i');
  changes++;
  if (onAdd) onAdd(items.back());
}

bool EventLog::clockSet(int64_t t, uint32_t up) {
  bool any = false;
  for (auto &e : items)
    if (e.thisBoot && !e.t && e.up <= up) { e.t = t - (up - e.up); any = true; }
  if (any) changes++;
  return any;
}

void EventLog::clear() {
  items.clear();
  changes++;
}

std::string EventLog::json(int64_t now, uint32_t up) const {
  std::string j = "{\"now\":" + std::to_string((long long)now) + ",\"up\":" + std::to_string(up) + ",\"e\":[";
  bool first = true;
  for (auto it = items.rbegin(); it != items.rend(); ++it) {
    j += std::string(first ? "" : ",") + "{\"t\":" + std::to_string((long long)it->t) + ",\"u\":" + std::to_string(it->up) +
         ",\"k\":\"" + it->kind + "\",\"c\":" + std::to_string(it->code) + ",\"d\":" + quote(it->detail) +
         ",\"b\":" + (it->thisBoot ? "1" : "0") + "}";
    first = false;
  }
  return j + "]}";
}
