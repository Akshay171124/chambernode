.PHONY: test test-cpp

test: test-cpp

test-cpp:
	cmake -S tests -B build/tests -G Ninja
	cmake --build build/tests
	ctest --test-dir build/tests --output-on-failure
