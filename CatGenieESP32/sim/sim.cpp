// Desktop simulator: the real control code and web page on http://localhost:8080
// Usage: build/sim [speed]     e.g. "build/sim 20" runs 20x faster
#include "api.h"
#include "../src/assets.h"
#include "simplant.h"
#include <arpa/inet.h>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

struct SimHal : Hal {
  SimPlant p;
  bool cat = false;
  std::map<std::string, std::string> disk{{"config", "catKind=1"}};
  void setOutput(Output o, bool on) override { p.out[o] = on; }
  void pauseMs(uint32_t) override {}
  int waterSensor() override { return p.sensor(); }
  bool waterValveOn() override { return p.valveOn(); }
  bool dryerOk() override { return !p.fuseBlown; }
  bool catSeen() override { return cat; }
  int catDistance() override { return cat ? 120 : 8190; }
  int minuteOfDay() override { time_t t = time(nullptr); auto *l = localtime(&t); return l->tm_hour * 60 + l->tm_min; }
  std::string load(const std::string &n) override { return disk[n]; }
  bool save(const std::string &n, const std::string &d) override { disk[n] = d; return true; }
};

static void sendAll(int c, const std::string &s) {
  for (size_t n = 0; n < s.size();) { ssize_t k = write(c, s.data() + n, s.size() - n); if (k <= 0) return; n += k; }
}

static void serve(int c, Genie &g, SimHal &h) {
  timeval tv{1, 0};
  setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  std::string q; char b[4096]; ssize_t k; size_t need = 0;
  while ((k = read(c, b, sizeof b)) > 0) {
    q.append(b, k);
    auto e = q.find("\r\n\r\n");
    if (e == std::string::npos) continue;
    auto cl = q.find("Content-Length: "); if (cl == std::string::npos) cl = q.find("content-length: ");
    need = e + 4 + (cl < e ? atoi(q.c_str() + cl + 16) : 0);
    if (q.size() >= need) break;
  }
  auto s1 = q.find(' '), s2 = q.find(' ', s1 + 1);
  if (s2 == std::string::npos) return;
  bool post = q.compare(0, 4, "POST") == 0;
  std::string path = q.substr(s1 + 1, s2 - s1 - 1), body = q.substr(q.find("\r\n\r\n") + 4), extra;
  path = path.substr(0, path.find('?'));
  Reply r;
  if (path == "/") path = "/index.html";
  if (path == "/api/system") r.body = post ? "{\"ok\":true}" : "{\"sim\":true,\"version\":\"simulator\",\"ssid\":\"\",\"ip\":\"localhost\",\"rssi\":0,\"tz\":\"EST5EDT,M3.2.0,M11.1.0\",\"mqttHost\":\"\",\"mqttPort\":1883,\"mqttUser\":\"\",\"mqttPub\":\"/home/openhab/cat\",\"mqttSub\":\"/home/cat\",\"mqttOk\":false,\"hasPassword\":false,\"ap\":false}";
  else if (path == "/api/sim" && post) {
    auto p = parseForm(body);
    bool on = p["on"] == "1";
    if (p["what"] == "cat") h.cat = on;
    if (p["what"] == "noWater") h.p.noWater = on;
    if (p["what"] == "drainBlocked") h.p.drainBlocked = on;
    if (p["what"] == "fuseBlown") h.p.fuseBlown = on;
    r = apiResult("");
  } else if (!apiHandle(g, post, path, body, r)) {
    r.code = 404; r.type = "text/plain"; r.body = "Not found";
    for (int i = 0; i < ASSET_COUNT; i++) if (path == ASSETS[i].path) {
      r = {200, ASSETS[i].type, std::string((const char *)ASSETS[i].data, ASSETS[i].size)};
      extra = "Content-Encoding: gzip\r\n";
    }
  }
  sendAll(c, "HTTP/1.1 " + std::to_string(r.code) + " x\r\nConnection: close\r\nCache-Control: no-store\r\n" + extra +
          "Content-Type: " + r.type + "\r\nContent-Length: " + std::to_string(r.body.size()) + "\r\n\r\n" + r.body);
}

int main(int argc, char **argv) {
  double speed = argc > 1 ? atof(argv[1]) : 1;
  signal(SIGPIPE, SIG_IGN);
  int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(8080); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(s, (sockaddr *)&a, sizeof a) || listen(s, 16)) { perror("port 8080"); return 1; }
  printf("CatGenie simulator at http://localhost:8080 (speed x%g)\n", speed); fflush(stdout);
  SimHal h; Genie g(h); g.begin(0);
  using clk = std::chrono::steady_clock;
  auto last = clk::now(); double simMs = 0; uint32_t done = 0;
  for (;;) {
    pollfd p{s, POLLIN, 0};
    if (poll(&p, 1, 10) > 0) { int c = accept(s, nullptr, nullptr); if (c >= 0) { serve(c, g, h); close(c); } }
    auto n = clk::now(); simMs += std::chrono::duration<double, std::milli>(n - last).count() * speed; last = n;
    while (done + 10 <= simMs) { done += 10; h.p.step(0.01); g.tick(done); }
  }
}
