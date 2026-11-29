#!/bin/bash
# Test runner for heap-visualizer
# Usage: ./run_tests.sh [test_name]

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
BUILD_DIR="$PROJECT_DIR/build"

# Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m'

log_info() { echo -e "${YELLOW}[INFO]${NC} $*"; }
log_pass() { echo -e "${GREEN}[PASS]${NC} $*"; }
log_fail() { echo -e "${RED}[FAIL]${NC} $*"; }

# Check dependencies
check_deps() {
    local missing=()
    for cmd in clang make python3; do
        command -v "$cmd" >/dev/null || missing+=("$cmd")
    done

    # Check for libdw, libelf, libbfd
    for lib in dw elf bfd; do
        pkg-config --exists "lib${lib}" 2>/dev/null || missing+=("lib${lib}-dev")
    done

    if [ ${#missing[@]} -gt 0 ]; then
        log_fail "Missing dependencies: ${missing[*]}"
        log_info "Install with: apt-get install -y ${missing[*]}"
        exit 1
    fi
}

# Build project
build_project() {
    log_info "Building heap-visualizer..."
    cd "$PROJECT_DIR"
    make clean
    make debug 2>&1 | tail -20

    if [ ! -f "$PROJECT_DIR/heapviz" ] || [ ! -f "$PROJECT_DIR/libheapviz.so" ]; then
        log_fail "Build failed - binaries not found"
        exit 1
    fi
    log_pass "Build successful"
}

# Build test binaries
build_tests() {
    log_info "Building test binaries..."
    cd "$PROJECT_DIR"
    make test-build 2>&1 | tail -10

    if [ ! -f "$PROJECT_DIR/test_heap_states" ]; then
        log_fail "Test binary not found"
        exit 1
    fi
    log_pass "Test binaries built"
}

# Run a single test
run_test() {
    local test_name="$1"
    local timeout_sec=30

    log_info "Running test: $test_name"

    # Start test process in background
    cd "$PROJECT_DIR"
    LD_LIBRARY_PATH="$PROJECT_DIR:$LD_LIBRARY_PATH" \
    ./test_heap_states "$test_name" > "test_${test_name}.log" 2>&1 &
    local test_pid=$!

    # Wait for process to set up
    sleep 2

    # Verify process is alive
    if ! kill -0 "$test_pid" 2>/dev/null; then
        log_fail "Test process $test_pid died"
        cat "test_${test_name}.log"
        return 1
    fi

    # Run heapviz
    local output_file="output_${test_name}.json"
    if ! LD_LIBRARY_PATH="$PROJECT_DIR:$LD_LIBRARY_PATH" \
         timeout "$timeout_sec" ./heapviz -p "$test_pid" -a glibc -f json -P > "$output_file" 2>&1; then
        log_fail "heapviz failed for $test_name"
        cat "$output_file"
        kill "$test_pid" 2>/dev/null
        wait "$test_pid" 2>/dev/null
        return 1
    fi

    # Clean up test process
    kill "$test_pid" 2>/dev/null
    wait "$test_pid" 2>/dev/null

    # Validate output
    if python3 "$SCRIPT_DIR/validate.py" "$test_name" < "$output_file"; then
        log_pass "Test $test_name passed"
        return 0
    else
        log_fail "Test $test_name validation failed"
        cat "$output_file"
        return 1
    fi
}

# Main
main() {
    check_deps
    build_project
    build_tests

    local tests=("basic_arena" "thread_arenas" "mmap_regions")
    local failed=0

    if [ $# -gt 0 ]; then
        tests=("$@")
    fi

    for test in "${tests[@]}"; do
        if run_test "$test"; then
            :
        else
            failed=$((failed + 1))
        fi
    done

    if [ $failed -eq 0 ]; then
        log_pass "All tests passed!"
        exit 0
    else
        log_fail "$failed test(s) failed"
        exit 1
    fi
}

main "$@"