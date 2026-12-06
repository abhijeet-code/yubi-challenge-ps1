CXX      := g++
CXXFLAGS := -O3 -std=c++20 -fno-fast-math -ffp-contract=off -Wall -Wextra -Werror -pthread
BUILD    := build

.PHONY: all build test run clean

all: build

build:
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) src/main.cpp -o $(BUILD)/bond_engine
	$(CXX) $(CXXFLAGS) tests/test_runner.cpp -o $(BUILD)/test_runner

test: build
	./$(BUILD)/test_runner

run: test
	./$(BUILD)/bond_engine --bonds data/sample_bonds.csv --curve data/sample_curve.csv --demand data/sample_demand.csv --bench 100000 --out $(BUILD)/eval_output.json

clean:
	rm -rf $(BUILD)