// The /api endpoints that need no hardware, shared by the firmware and the simulator.
#pragma once
#include "genie.h"
struct Reply { int code = 200; std::string type = "application/json", body; };
bool apiHandle(Genie &g, bool post, const std::string &path, const std::string &body, Reply &r);
Reply apiResult(const std::string &error);      // {"ok":true} or 400 with {"error":...}
