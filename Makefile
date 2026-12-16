DOTNET ?= $(shell command -v dotnet 2>/dev/null || echo $(HOME)/.dotnet/dotnet)

.PHONY: test test-cpp test-dotnet

test: test-cpp test-dotnet

test-cpp:
	cmake -S tests -B build/tests -G Ninja
	cmake --build build/tests
	ctest --test-dir build/tests --output-on-failure

test-dotnet:
	$(DOTNET) test host/ChamberNode.sln

# Firmware toolchain. An environment variable of the same name wins over these
# defaults; all are exported so CMake and the Pico SDK see them.
PICO_SDK_PATH ?= $(HOME)/pico/pico-sdk
PICO_TOOLCHAIN_PATH ?= $(HOME)/opt/arm-gnu-toolchain-14.3.rel1-darwin-arm64-arm-none-eabi
# The SDK needs picotool to write the UF2. If none is installed it clones and
# builds one; this keeps that build outside build/firmware so it is reused.
PICOTOOL_FETCH_FROM_GIT_PATH ?= $(CURDIR)/build/picotool
export PICO_SDK_PATH PICO_TOOLCHAIN_PATH PICOTOOL_FETCH_FROM_GIT_PATH

.PHONY: firmware

firmware:
	cmake -S firmware -B build/firmware -G Ninja -DPICO_BOARD=pico -DCMAKE_BUILD_TYPE=Release && cmake --build build/firmware
