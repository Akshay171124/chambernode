DOTNET ?= $(shell command -v dotnet 2>/dev/null || echo $(HOME)/.dotnet/dotnet)

.PHONY: test test-cpp test-dotnet test-tools chips firmware cli sim sim-smoke captures check-captures figures

test: test-cpp test-dotnet test-tools

test-cpp:
	cmake -S tests -B build/tests -G Ninja
	cmake --build build/tests
	ctest --test-dir build/tests --output-on-failure

test-dotnet:
	$(DOTNET) test host/ChamberNode.sln

test-tools:
	PYTHONDONTWRITEBYTECODE=1 python3 -I -m unittest discover -s tools/tests -t tools
	PYTHONDONTWRITEBYTECODE=1 python3 -I tools/gen_vectors.py --check

WOKWI ?= $(shell command -v wokwi-cli 2>/dev/null || echo $(HOME)/bin/wokwi-cli)

chips:
	mkdir -p build/chips
	$(WOKWI) chip compile sim/chips/bme280/bme280_model.c sim/chips/bme280/bme280.chip.c -o build/chips/bme280.chip.wasm
	$(WOKWI) chip compile sim/chips/w25q/w25q_model.c sim/chips/w25q/w25q.chip.c -o build/chips/w25q.chip.wasm
	$(WOKWI) chip compile sim/chips/bus_jammer/bus_jammer.chip.c -o build/chips/bus_jammer.chip.wasm
	cp sim/chips/bme280/bme280.chip.json sim/chips/w25q/w25q.chip.json sim/chips/bus_jammer/bus_jammer.chip.json build/chips/

# Firmware toolchain. An environment variable of the same name wins over these
# defaults; all are exported so CMake and the Pico SDK see them.
PICO_SDK_PATH ?= $(HOME)/pico/pico-sdk
PICO_TOOLCHAIN_PATH ?= $(HOME)/opt/arm-gnu-toolchain-14.3.rel1-darwin-arm64-arm-none-eabi
# The SDK needs picotool to write the UF2. If none is installed it clones and
# builds one; this keeps that build outside build/firmware so it is reused.
PICOTOOL_FETCH_FROM_GIT_PATH ?= $(CURDIR)/build/picotool
export PICO_SDK_PATH PICO_TOOLCHAIN_PATH PICOTOOL_FETCH_FROM_GIT_PATH


firmware:
	cmake -S firmware -B build/firmware -G Ninja -DPICO_BOARD=pico -DCMAKE_BUILD_TYPE=Release && cmake --build build/firmware

# Simulation. These need WOKWI_CLI_TOKEN (tools/sim_run.sh sources ~/.config/wokwi/env)
# and the built firmware and chips. check-captures needs neither.
cli:
	$(DOTNET) build host/src/ChamberNode.Cli -c Release --nologo -v quiet

# make sim ARGS="ping hello" runs those CLI arguments and exits.
# make sim with no ARGS leaves the simulator up (serial on localhost:4000)
# until Ctrl-C, for use from another terminal.
sim: cli
	tools/sim_run.sh -- $(ARGS)

sim-smoke: cli
	tools/sim_smoke.sh

captures: cli
	tools/capture.sh

check-captures:
	tools/check_captures.sh

# Regenerate the SVG figures in docs/figures from the committed captures and
# sim/diagram.json. Needs sigrok-cli (for the decoder annotations), like
# check-captures; uses no Wokwi minutes.
figures:
	PYTHONDONTWRITEBYTECODE=1 python3 -I tools/render_capture.py
	PYTHONDONTWRITEBYTECODE=1 python3 -I tools/render_diagram.py
