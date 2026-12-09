CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Werror
CPPFLAGS += -Iinclude
LDLIBS += -lzmq

all: build/controller build/worker

build/controller: src/controller.cpp src/protocol.cpp include/protocol.h | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/controller.cpp src/protocol.cpp $(LDLIBS) -o $@

build/worker: src/worker.cpp src/protocol.cpp include/protocol.h | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/worker.cpp src/protocol.cpp $(LDLIBS) -o $@

build:
	mkdir -p build

clean:
	rm -rf build

.PHONY: all clean
