# Heap Visualizer - Test Suite

## Overview

This directory contains deterministic test programs and validation scripts for the heap-visualizer project.

## Test Programs

### `test_heap_states.c`

Compiles to a test binary that creates known heap states for verification:

| Test | Description | Expected Heap State |
|------|-------------|---------------------|
| `basic_arena` | Allocates/frees various sizes | Fastbins, unsorted, small/large bins populated |
| `thread_arenas` | Spawns 4 threads doing allocations | 1 main + 4 thread arenas |
| `mmap_regions` | Creates mmap regions via mmap/malloc | 3 mmap regions (4K, 64K, ~200K) |
| `heap_corruption` | Intentional overflow/UAF/double-free | Corrupted headers, double-free in tcache |
| `jemalloc` | Requires `-ljemalloc` linking | Jemalloc arena state |

### Building Tests

```bash
# From project root
make test-build
```

This produces `test_heap_states` binary linked against `libheapviz.so`.

## Running Tests

### Automated (Linux/macOS)

```bash
# Run all tests
./test/run_tests.sh

# Run specific test
./test/run_tests.sh basic_arena
```

### Manual Testing

```bash
# Terminal 1: Start test program (keeps alive for 300s)
LD_LIBRARY_PATH=. ./test_heap_states basic_arena

# Terminal 2: Run heapviz against it
LD_LIBRARY_PATH=. ./heapviz -p <PID> -a glibc -f json -P | python3 -m json.tool
```

### Docker

```bash
# Build image
docker build -t heapviz .

# Run tests in container (requires --cap-add=SYS_PTRACE)
docker run --rm --cap-add=SYS_PTRACE --security-opt seccomp=unconfined \
  -v $(pwd):/workspace heapviz bash -c "cd /workspace && ./test/run_tests.sh"

# Or use docker-compose
docker-compose run heapviz-test
```

## Validation

The `validate.py` script reads JSON output from stdin and validates against expected values:

```bash
# Direct validation
./heapviz -p <PID> -a glibc -f json -P | python3 test/validate.py basic_arena
```

### Expected Outputs

#### basic_arena
```json
{
  "fastbins": {"0x20": 7, "0x40": 1},
  "unsorted_count": 1,
  "smallbins": {"256": 1, "1024": 1},
  "largebins": {"2048": 1, "4096": 1}
}
```

#### thread_arenas
```json
{"arena_count": 5}
```

#### mmap_regions
```json
{"mmap_count": 3}
```

## CI Integration

GitHub Actions workflow (`.github/workflows/ci.yml`) runs:
1. Ubuntu: Build + all 3 automated tests
2. macOS: Build verification
3. Windows: Cross-compile syntax check
4. Static analysis (cppcheck)

## Adding New Tests

1. Add test function to `test_heap_states.c`
2. Add case to `main()` switch
3. Add expected values to `TEST_SPECS` in `validate.py`
4. Add validator function and register in `VALIDATORS`
5. Test manually, then CI will run automatically

## Debugging Test Failures

```bash
# Check test process log
cat test_basic_arena.log

# Check heapviz output
cat output_basic_arena.json

# Run with verbose heapviz
./heapviz -p <PID> -a glibc -f summary -P

# Attach gdb to test process
gdb -p <PID>
```