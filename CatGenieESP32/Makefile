# Desktop builds. The firmware itself is built with PlatformIO (see README.md in the folder above).
CXXFLAGS = -std=c++17 -O1 -g -Wall -Wextra -Ilib/genie -Isrc
CORE = lib/genie/tasklist.cpp lib/genie/genie.cpp lib/genie/api.cpp lib/genie/improv.cpp lib/genie/eventlog.cpp lib/genie/visitlog.cpp src/assets.cpp
DEPS = $(CORE) $(wildcard lib/genie/*.h src/assets.h)

test: build/test
	./build/test
sim: build/sim
	./build/sim $(SPEED)
src/assets.cpp: $(wildcard web/* tasklists/*) tools/embed.py
	python3 tools/embed.py .
build/test: test/test.cpp $(DEPS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -D_GLIBCXX_ASSERTIONS $(SAN) -o $@ $< $(CORE)
build/sim: sim/sim.cpp $(DEPS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -o $@ $< $(CORE)
.PHONY: test sim
