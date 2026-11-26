# Builds proteas_stc against LLVM and Clang 17.
#
#   make                                      uses llvm-config from the PATH
#   make LLVM_CONFIG=/path/to/bin/llvm-config uses another LLVM installation
#
# Local settings can go in config.mk, which is read if it exists.

-include config.mk

.DEFAULT_GOAL := all

LLVM_CONFIG ?= llvm-config

LLVM_CXXFLAGS := $(shell $(LLVM_CONFIG) --cxxflags)
LLVM_LDFLAGS := $(shell $(LLVM_CONFIG) --ldflags --libs --system-libs)

# A static LLVM (the release packages) needs every Clang library, a shared
# one (most Linux distributions) only libclang-cpp.
ifeq ($(shell $(LLVM_CONFIG) --shared-mode),shared)
CLANG_LIBS ?= -lclang-cpp
else
CLANG_LIBS ?= \
	-Wl,--start-group \
	-lclangAST \
	-lclangASTMatchers \
	-lclangAnalysis \
	-lclangBasic \
	-lclangDriver \
	-lclangEdit \
	-lclangFrontend \
	-lclangLex \
	-lclangParse \
	-lclangSema \
	-lclangSerialization \
	-lclangSupport \
	-lclangTooling \
	-lclangToolingCore \
	-lclangFormat \
	-lclangToolingInclusions \
	-lclangRewrite \
	-lclangAPINotes \
	-Wl,--end-group
endif

CXXFLAGS ?= -O2 -g

SOURCES := $(wildcard src/*.cpp)
TARGET := build/proteas_stc

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SOURCES) $(wildcard src/*.h)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(LLVM_CXXFLAGS) $(SOURCES) $(CLANG_LIBS) \
		$(LLVM_LDFLAGS) -o $@

clean:
	rm -rf build
