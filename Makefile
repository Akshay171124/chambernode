DOTNET ?= $(shell command -v dotnet 2>/dev/null || echo $(HOME)/.dotnet/dotnet)

.PHONY: test test-cpp test-dotnet chips

test: test-cpp test-dotnet

test-cpp:
	cmake -S tests -B build/tests -G Ninja
	cmake --build build/tests
	ctest --test-dir build/tests --output-on-failure

test-dotnet:
	$(DOTNET) test host/ChamberNode.sln

WOKWI ?= $(HOME)/bin/wokwi-cli

chips:
	mkdir -p build/chips
	$(WOKWI) chip compile sim/chips/bme280/bme280_model.c sim/chips/bme280/bme280.chip.c -o build/chips/bme280.chip.wasm
	$(WOKWI) chip compile sim/chips/w25q/w25q_model.c sim/chips/w25q/w25q.chip.c -o build/chips/w25q.chip.wasm
	$(WOKWI) chip compile sim/chips/bus_jammer/bus_jammer.chip.c -o build/chips/bus_jammer.chip.wasm
	cp sim/chips/bme280/bme280.chip.json sim/chips/w25q/w25q.chip.json sim/chips/bus_jammer/bus_jammer.chip.json build/chips/
