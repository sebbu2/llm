CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Iinclude
CORE = src/savefmt.cpp src/lzstring.cpp

test: build/test_savefmt
	./build/test_savefmt

build/test_savefmt: tests/test_savefmt.cpp $(CORE) include/savefmt.h
	@mkdir -p build
	$(CXX) $(CXXFLAGS) tests/test_savefmt.cpp $(CORE) -lz -o $@

clean:
	rm -rf build
.PHONY: test clean

build/savetool: tools/savetool.cpp $(CORE) include/savefmt.h
	@mkdir -p build
	$(CXX) $(CXXFLAGS) tools/savetool.cpp $(CORE) -lz -o $@
tools: build/savetool
.PHONY: tools
