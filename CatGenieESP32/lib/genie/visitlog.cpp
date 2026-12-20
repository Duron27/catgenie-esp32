#include "visitlog.h"
#include <cstdio>
#include <cstdlib>

// One line each: t|up|secs|mm|cleaning
void VisitLog::load(const std::string &text) {
  items.clear();
  changes++;
  if (text.size() > MAX_FILE) return;               // not ours, or damaged: start afresh
  size_t a = 0;
  while (a < text.size()) {
    size_t b = text.find('\n', a);
    if (b == std::string::npos) b = text.size();
    std::string line = text.substr(a, b - a);
    a = b + 1;
    long long t; unsigned long up, secs; int mm, cl;
    if (sscanf(line.c_str(), "%lld|%lu|%lu|%d|%d", &t, &up, &secs, &mm, &cl) != 5) continue;
    Visit v;
    v.t = t; v.up = up; v.secs = secs; v.mm = mm; v.cleaning = cl != 0;
    items.push_back(v);
    if ((int)items.size() > MAX) items.pop_front();
  }
}

std::string VisitLog::text() const {
  std::string s;
  char b[64];
  for (auto &v : items) {
    snprintf(b, sizeof b, "%lld|%lu|%lu|%d|%d\n", (long long)v.t, (unsigned long)v.up, (unsigned long)v.secs, v.mm, v.cleaning ? 1 : 0);
    s += b;
  }
  return s;
}

void VisitLog::add(const Visit &v) {
  items.push_back(v);
  items.back().thisBoot = true;
  while ((int)items.size() > MAX) items.pop_front();
  changes++;
}

bool VisitLog::clockSet(int64_t t, uint32_t up) {
  bool any = false;
  for (auto &v : items)
    if (v.thisBoot && !v.t && v.up <= up) { v.t = t - (up - v.up); any = true; }
  if (any) changes++;
  return any;
}

void VisitLog::clear() {
  items.clear();
  changes++;
}

std::string VisitLog::json(int64_t now, uint32_t up) const {
  std::string j = "{\"now\":" + std::to_string((long long)now) + ",\"up\":" + std::to_string(up) + ",\"v\":[";
  j.reserve(j.size() + items.size() * 32);
  char b[80];
  bool first = true;
  for (auto it = items.rbegin(); it != items.rend(); ++it) {
    snprintf(b, sizeof b, "%s[%lld,%lu,%lu,%d,%d,%d]", first ? "" : ",", (long long)it->t, (unsigned long)it->up,
             (unsigned long)it->secs, it->mm, it->cleaning ? 1 : 0, it->thisBoot ? 1 : 0);
    j += b;
    first = false;
  }
  return j + "]}";
}
