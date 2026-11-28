CMAKE ?= cmake
BUILD_DIR ?= build
BUILD_TYPE ?= Release
JOBS ?= $(shell nproc 2>/dev/null || echo 2)
PREFIX ?= /usr/local
ARGS ?=

.PHONY: all configure build test run install clean help

all: build

configure:
	$(CMAKE) -S . -B $(BUILD_DIR) \
		-DCMAKE_BUILD_TYPE=$(BUILD_TYPE) \
		-DBUILD_TESTING=ON

build: configure
	$(CMAKE) --build $(BUILD_DIR) --parallel $(JOBS)

test: build
	ctest --test-dir $(BUILD_DIR) --output-on-failure

run: build
	./$(BUILD_DIR)/nb-editor $(ARGS)

install: build
	$(CMAKE) --install $(BUILD_DIR) --prefix $(PREFIX)

clean:
	rm -rf $(BUILD_DIR)

help:
	@printf '%s\n' \
	  'make              Configure and build NB Editor' \
	  'make test         Build and run tests' \
	  'make run ARGS="file.truck"  Build and launch NB Editor' \
	  'make clean        Remove the build directory' \
	  'make install PREFIX=/usr/local'
