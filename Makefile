DOTNET ?= $(shell command -v dotnet 2>/dev/null || echo $(HOME)/.dotnet/dotnet)

.PHONY: test test-cpp test-dotnet

test: test-cpp test-dotnet

test-cpp:
	cmake -S tests -B build/tests -G Ninja
	cmake --build build/tests
	ctest --test-dir build/tests --output-on-failure

test-dotnet:
	$(DOTNET) test host/ChamberNode.sln
