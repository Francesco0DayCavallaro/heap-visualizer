# heap-visualizer
Userspace heap introspection library and CLI for glibc malloc, jemalloc, and Linux kernel slab allocators. Extracts arena, freelist, cache, and chunk metadata from live processes (/proc/pid/maps + ptrace`) or crash dumps (vmcore, coredump).
