# Heap Visualizer

Userspace heap introspection library and CLI for glibc malloc, jemalloc, and Linux kernel slab allocators. Extracts arena, freelist, cache, and chunk metadata from live processes (`/proc/pid/maps` + `ptrace`) or crash dumps (`vmcore`, coredump).

## Features

- **glibc malloc** (ptmalloc2): main arena, thread arenas, fastbins, unsorted bin, small/large bins, tcache, top chunk, mmap regions
- **jemalloc**: arenas, chunks, runs, bins, extent hooks, tcache, stats
- **Linux kernel slab**: kmalloc caches (slab/slub/slob), slab objects, freelist, partial/full slabs, per-CPU caches
- **Output formats**: JSON, GraphML (for Neo4j/Graphviz/yEd), raw struct dump, summary tables
- **DWARF-based offset resolution**: Runtime structure layout from debug symbols
- **Sparse vmcore reader**: Handles GB-sized kdump files via lazy mmap
- **Zero dependencies** (libc only), single-header option available

## Quick Start (Docker)

```bash
# Build and run tests in container (handles all dependencies)
docker-compose run heapviz-test

# Or development shell
docker-compose run heapviz-dev
```

## Build (Linux)

### Requirements
```bash
# Ubuntu/Debian
apt-get install -y clang make libdw-dev libelf-dev libbfd-dev libiberty-dev pkg-config

# Arch
pacman -S clang make elfutils binutils

# Fedora
dnf install clang make elfutils-libelf-devel binutils-devel
```

### Build Commands
```bash
make              # builds libheapviz.so + heapviz CLI (debug)
make release      # optimized build
make static       # static library (libheapviz.a)
make test-build   # builds test binaries
make test         # runs unit tests (requires running test process)
```

## Usage

### CLI

```bash
# Live process (requires ptrace scope permission)
heapviz -p $(pidof target) --allocator glibc --format json

# Coredump
heapviz -c core.1234 --allocator glibc --format summary

# Kernel vmcore (requires root + debug symbols)
heapviz -k vmcore --allocator slab --cache kmalloc-256 --format json

# Specific arena/cache/bin
heapviz -p $PID --allocator glibc --arena 0 --bin unsorted --format graphml
```

### Output Formats

| Format | Flag | Use Case |
|--------|------|----------|
| JSON | `-f json` | Programmatic parsing, APIs |
| GraphML | `-f graphml` | Visualization (yEd, Gephi, Cytoscape) |
| Summary | `-f summary` | Human-readable tables |
| Raw | `-f raw` | Raw struct dump |

### Library API

```c
#include "heapviz.h"

// Open live process
hv_context_t *ctx = hv_open_pid(pid, HV_ALLOC_GLIBC);

// Or open coredump
hv_context_t *ctx = hv_open_core("core.1234", HV_ALLOC_GLIBC);

// Or open kernel vmcore
hv_context_t *ctx = hv_open_vmcore("vmcore", "/usr/lib/debug/boot/vmlinux-$(uname -r)");

// Get main arena
hv_arena_t *arena = hv_glibc_main_arena(ctx);

// Iterate chunks
hv_glibc_iterate_chunks(arena, [](hv_chunk_t *chunk, void *user) {
    printf("Chunk: 0x%lx size=%zu free=%d\n", 
           hv_chunk_addr(chunk), hv_chunk_size(chunk), hv_chunk_is_free(chunk));
    return 0;
}, NULL);

// Collect statistics
hv_stats_t *stats = hv_stats_new();
hv_collect_stats(ctx, stats);
printf("Total: %zu chunks, %zu bytes\n", 
       hv_stats_total_chunks(stats), hv_stats_total_bytes(stats));
hv_stats_free(stats);

// Dump to JSON/GraphML
hv_output_opts_t opts = hv_default_output_opts;
opts.format = HV_FMT_JSON;
opts.out = stdout;
hv_dump_stats(stats, &opts);

hv_close(ctx);
```

## Architecture

```
heap-visualizer/
├── include/heapviz.h         # Public API
├── src/
│   ├── core.c                # Context, ptrace/vmcore/core backends, symbol resolution
│   ├── dwarf.c               # DWARF offset resolution (libdw/libdwfl)
│   ├── vmcore.c              # Sparse ELF vmcore reader (kdump, /proc/kcore)
│   ├── glibc/
│   │   └── arena.c           # Complete ptmalloc2: arenas, bins, chunks, tcache, mmap
│   ├── jemalloc/
│   │   └── arena.c           # Jemalloc 5.x: arenas, bins, extents, tcache, rtree
│   ├── slab/
│   │   └── cache.c           # Linux SLAB/SLUB: kmem_cache, slabs, objects, per-CPU
│   ├── stats.c               # Unified statistics across all allocators
│   └── output/
│       ├── output.c          # Format dispatcher
│       ├── json.c            # JSON output
│       ├── graphml.c         # GraphML output
│       └── summary.c         # Human-readable summary
├── test/                     # Unit tests with deterministic heap states
│   ├── test_heap_states.c    # Test programs (basic_arena, thread_arenas, mmap_regions, ...)
│   ├── validate.py           # JSON output validator
│   └── run_tests.sh          # Automated test runner
├── bindings/python/          # Python bindings (WIP)
├── .github/workflows/ci.yml  # GitHub Actions CI
├── Dockerfile                # Development/test container
├── docker-compose.yml        # docker-compose run heapviz-test
├── Makefile
└── CMakeLists.txt
```

## Supported Allocators

| Allocator | Versions | Structures Parsed |
|-----------|----------|-------------------|
| glibc malloc | 2.27 – 2.40+ | `malloc_chunk`, `malloc_state`, `heap_info`, `tcache_perthread_struct`, `malloc_par` |
| jemalloc | 5.0 – 5.3+ | `arena_t`, `chunk_t`, `bin_t`, `tcache_t`, `extent_hooks_t` |
| Linux SLAB | 4.19 – 6.8+ | `kmem_cache`, `slab`, `page`, `freelist`, `kmem_cache_cpu` |
| Linux SLUB | 4.19 – 6.8+ | `kmem_cache`, `slab`, `page`, `freelist`, `cpu_slab` |

## Backend Support

| Backend | glibc | jemalloc | slab | Notes |
|---------|-------|----------|------|-------|
| `ptrace` (live) | ✅ | ✅ | ❌ | Requires `CAP_SYS_PTRACE` |
| `core` (coredump) | ✅ | ✅ | ❌ | ELF coredump |
| `vmcore` (kdump) | ❌ | ❌ | ✅ | Requires root, vmlinux |

## Requirements

- **Linux** (ptrace, `/proc`, `/sys/kernel/debug`)
- **Root** for kernel slab / vmcore access
- **Debug symbols** (`/usr/lib/debug`, `vmlinux` with `CONFIG_DEBUG_INFO=y`)
- **Kernel headers** matching running kernel (for slab offsets)
- **libdw/libdwfl** (elfutils) for DWARF offset resolution
- **libelf** for vmcore parsing

## Testing

```bash
# Automated (runs build + 3 tests)
./test/run_tests.sh

# Manual
LD_LIBRARY_PATH=. ./test_heap_states basic_arena &
# In another terminal:
LD_LIBRARY_PATH=. ./heapviz -p <PID> -a glibc -f json -P | python3 -m json.tool
```

### Test Cases

| Test | Description | Validation |
|------|-------------|------------|
| `basic_arena` | Fastbins, unsorted, small/large bins | Bin counts, chunk sizes |
| `thread_arenas` | 4 threads → 5 arenas | Arena count = 5 |
| `mmap_regions` | mmap + large malloc | 3 mmap regions |
| `heap_corruption` | Overflow, UAF, double-free | Detection (manual) |
| `jemalloc` | Requires `-ljemalloc` | Jemalloc structures |

## CI/CD

GitHub Actions (`.github/workflows/ci.yml`):
- **Ubuntu**: Build + test + static analysis (cppcheck)
- **macOS**: Build verification
- **Windows**: Cross-compile syntax check

## License

MIT