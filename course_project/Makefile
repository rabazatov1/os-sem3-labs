CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic -Werror
CPPFLAGS += -Iinclude
PYTHON ?= python3
HEADERS := $(wildcard include/*.h)

all: build/server build/client

build/server: src/server.cpp src/game.cpp src/board.cpp src/stats.cpp src/ipc.cpp $(HEADERS) | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(filter %.cpp,$^) $(LDFLAGS) -o $@

build/client: src/client.cpp src/ipc.cpp $(HEADERS) | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(filter %.cpp,$^) $(LDFLAGS) -o $@

build/test_board: tests/board.cpp src/board.cpp include/board.h | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(filter %.cpp,$^) $(LDFLAGS) -o $@

build:
	mkdir -p build

test: all build/test_board
	./build/test_board
	$(PYTHON) tests/integration.py ./build/server ./build/client

clean:
	rm -rf build

.PHONY: all test clean
