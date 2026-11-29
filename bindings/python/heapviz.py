#!/usr/bin/env python3
"""
heapviz Python bindings (ctypes-based)

Provides high-level Python API for heap visualization.
"""

import ctypes
import ctypes.util
import os
import sys
from enum import IntEnum
from typing import Optional, List, Dict, Any, Iterator, Callable
from dataclasses import dataclass
from pathlib import Path


class Allocator(IntEnum):
    GLIBC = 1
    JEMALLOC = 2
    SLAB = 3


class Format(IntEnum):
    JSON = 1
    GRAPHML = 2
    SUMMARY = 3
    RAW = 4


class Error(IntEnum):
    OK = 0
    NOMEM = -1
    PERM = -2
    NOSYM = -3
    PARSE = -4
    VERSION = -5
    BACKEND = -6
    NOTFOUND = -7


class GlibcBinType(IntEnum):
    FAST = 0
    UNSORTED = 1
    SMALL = 2
    LARGE = 3
    TCACHE = 4


# Exception hierarchy
class HeapVizError(Exception):
    def __init__(self, err: Error, msg: str = ""):
        self.err = err
        super().__init__(f"{err.name}: {msg or _strerror(err)}")


def _strerror(err: Error) -> str:
    messages = {
        Error.OK: "Success",
        Error.NOMEM: "Out of memory",
        Error.PERM: "Permission denied (ptrace/root required)",
        Error.NOSYM: "Missing debug symbols",
        Error.PARSE: "Structure parsing failed",
        Error.VERSION: "Unsupported allocator version",
        Error.BACKEND: "Backend error",
        Error.NOTFOUND: "Not found",
    }
    return messages.get(err, f"Unknown error ({err})")


# Load library
def _load_lib() -> ctypes.CDLL:
    lib_name = "heapviz"
    lib_path = ctypes.util.find_library(lib_name)
    if not lib_path:
        # Try local build directory
        for base in [".", "..", "../..", os.path.dirname(__file__)]:
            for ext in [".so", ".dylib", ".dll"]:
                candidate = Path(base) / f"lib{lib_name}{ext}"
                if candidate.exists():
                    lib_path = str(candidate)
                    break
    if not lib_path:
        raise ImportError(f"Could not find lib{lib_name}.so. Build and install heap-visualizer first.")
    return ctypes.CDLL(lib_path)


_lib = _load_lib()

# Type definitions
class Opaque(ctypes.Structure):
    _fields_ = []


HVContext = ctypes.POINTER(Opaque)
HVArena = ctypes.POINTER(Opaque)
HVBin = ctypes.POINTER(Opaque)
HVChunk = ctypes.POINTER(Opaque)
HVCache = ctypes.POINTER(Opaque)
HVSlab = ctypes.POINTER(Opaque)
HVObject = ctypes.POINTER(Opaque)
HVStats = ctypes.POINTER(Opaque)

# Function signatures
_lib.hv_version.restype = ctypes.c_char_p
_lib.hv_api_version.restype = ctypes.c_int
_lib.hv_strerror.argtypes = [ctypes.c_int]
_lib.hv_strerror.restype = ctypes.c_char_p
_lib.hv_last_error.argtypes = [HVContext]
_lib.hv_last_error.restype = ctypes.c_int

# Context management
_lib.hv_open_pid.argtypes = [ctypes.c_int, ctypes.c_int]
_lib.hv_open_pid.restype = HVContext

_lib.hv_open_core.argtypes = [ctypes.c_char_p, ctypes.c_int]
_lib.hv_open_core.restype = HVContext

_lib.hv_open_vmcore.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
_lib.hv_open_vmcore.restype = HVContext

_lib.hv_close.argtypes = [HVContext]

# glibc API
_lib.hv_glibc_main_arena.argtypes = [HVContext]
_lib.hv_glibc_main_arena.restype = HVArena

_lib.hv_glibc_thread_arena.argtypes = [HVContext, ctypes.c_size_t]
_lib.hv_glibc_thread_arena.restype = HVArena

_lib.hv_glibc_arena_count.argtypes = [HVContext]
_lib.hv_glibc_arena_count.restype = ctypes.c_size_t

# Chunk accessors
_lib.hv_chunk_addr.argtypes = [HVChunk]
_lib.hv_chunk_addr.restype = ctypes.c_uint64

_lib.hv_chunk_size.argtypes = [HVChunk]
_lib.hv_chunk_size.restype = ctypes.c_size_t

_lib.hv_chunk_is_free.argtypes = [HVChunk]
_lib.hv_chunk_is_free.restype = ctypes.c_int

_lib.hv_chunk_is_mmap.argtypes = [HVChunk]
_lib.hv_chunk_is_mmap.restype = ctypes.c_int

_lib.hv_chunk_fd.argtypes = [HVChunk]
_lib.hv_chunk_fd.restype = ctypes.c_uint64

_lib.hv_chunk_bk.argtypes = [HVChunk]
_lib.hv_chunk_bk.restype = ctypes.c_uint64

# Slab API
_lib.hv_slab_find_cache.argtypes = [HVContext, ctypes.c_char_p]
_lib.hv_slab_find_cache.restype = HVCache

_lib.hv_cache_name.argtypes = [HVCache]
_lib.hv_cache_name.restype = ctypes.c_char_p

_lib.hv_cache_object_size.argtypes = [HVCache]
_lib.hv_cache_object_size.restype = ctypes.c_size_t

_lib.hv_cache_addr.argtypes = [HVCache]
_lib.hv_cache_addr.restype = ctypes.c_uint64

_lib.hv_slab_addr.argtypes = [HVSlab]
_lib.hv_slab_addr.restype = ctypes.c_uint64

_lib.hv_slab_is_partial.argtypes = [HVSlab]
_lib.hv_slab_is_partial.restype = ctypes.c_int

_lib.hv_slab_is_full.argtypes = [HVSlab]
_lib.hv_slab_is_full.restype = ctypes.c_int

_lib.hv_slab_inuse.argtypes = [HVSlab]
_lib.hv_slab_inuse.restype = ctypes.c_size_t

_lib.hv_slab_objects.argtypes = [HVSlab]
_lib.hv_slab_objects.restype = ctypes.c_size_t

_lib.hv_object_addr.argtypes = [HVObject]
_lib.hv_object_addr.restype = ctypes.c_uint64

_lib.hv_object_is_free.argtypes = [HVObject]
_lib.hv_object_is_free.restype = ctypes.c_int

# Stats
_lib.hv_stats_new.restype = HVStats
_lib.hv_stats_free.argtypes = [HVStats]
_lib.hv_collect_stats.argtypes = [HVContext, HVStats]
_lib.hv_collect_stats.restype = ctypes.c_int

_lib.hv_stats_total_arenas.argtypes = [HVStats]
_lib.hv_stats_total_arenas.restype = ctypes.c_size_t

_lib.hv_stats_total_chunks.argtypes = [HVStats]
_lib.hv_stats_total_chunks.restype = ctypes.c_size_t

_lib.hv_stats_free_chunks.argtypes = [HVStats]
_lib.hv_stats_free_chunks.restype = ctypes.c_size_t

_lib.hv_stats_total_bytes.argtypes = [HVStats]
_lib.hv_stats_total_bytes.restype = ctypes.c_size_t

_lib.hv_stats_free_bytes.argtypes = [HVStats]
_lib.hv_stats_free_bytes.restype = ctypes.c_size_t

_lib.hv_stats_largest_free.argtypes = [HVStats]
_lib.hv_stats_largest_free.restype = ctypes.c_size_t

# Slab stats
_lib.hv_stats_slab_total_caches.argtypes = [HVStats]
_lib.hv_stats_slab_total_caches.restype = ctypes.c_size_t

_lib.hv_stats_slab_total_slabs.argtypes = [HVStats]
_lib.hv_stats_slab_total_slabs.restype = ctypes.c_size_t

_lib.hv_stats_slab_total_objects.argtypes = [HVStats]
_lib.hv_stats_slab_total_objects.restype = ctypes.c_size_t

_lib.hv_stats_slab_free_objects.argtypes = [HVStats]
_lib.hv_stats_slab_free_objects.restype = ctypes.c_size_t

_lib.hv_stats_slab_total_bytes.argtypes = [HVStats]
_lib.hv_stats_slab_total_bytes.restype = ctypes.c_size_t

_lib.hv_stats_slab_used_bytes.argtypes = [HVStats]
_lib.hv_stats_slab_used_bytes.restype = ctypes.c_size_t


# ============================================================================
# High-Level Python API
# ============================================================================

@dataclass
class Chunk:
    addr: int
    size: int
    free: bool
    mmap: bool
    fd: int = 0
    bk: int = 0

    @property
    def end(self) -> int:
        return self.addr + self.size


@dataclass
class Arena:
    index: int
    addr: int
    is_main: bool
    chunks: List[Chunk]

    def __len__(self) -> int:
        return len(self.chunks)

    def free_chunks(self) -> List[Chunk]:
        return [c for c in self.chunks if c.free]

    def allocated_chunks(self) -> List[Chunk]:
        return [c for c in self.chunks if not c.free]


@dataclass
class SlabCache:
    name: str
    addr: int
    object_size: int
    slabs: List['Slab']

    def __len__(self) -> int:
        return len(self.slabs)


@dataclass
class Slab:
    addr: int
    partial: bool
    full: bool
    free: bool
    inuse: int
    total_objects: int
    objects: List['SlabObject']


@dataclass
class SlabObject:
    addr: int
    free: bool


@dataclass
class Stats:
    total_arenas: int = 0
    total_chunks: int = 0
    free_chunks: int = 0
    total_bytes: int = 0
    free_bytes: int = 0
    largest_free: int = 0
    mmap_regions: int = 0
    mmap_bytes: int = 0

    # Slab-specific
    slab_total_caches: int = 0
    slab_total_slabs: int = 0
    slab_partial_slabs: int = 0
    slab_full_slabs: int = 0
    slab_free_slabs: int = 0
    slab_total_objects: int = 0
    slab_free_objects: int = 0
    slab_total_bytes: int = 0
    slab_used_bytes: int = 0


class Context:
    """High-level context manager for heap analysis."""

    def __init__(self, ctx: HVContext):
        self._ctx = ctx
        self._closed = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_val, exc_tb):
        self.close()

    def close(self):
        if not self._closed and self._ctx:
            _lib.hv_close(self._ctx)
            self._ctx = None
            self._closed = True

    def __del__(self):
        self.close()

    @staticmethod
    def open_pid(pid: int, allocator: Allocator = Allocator.GLIBC) -> 'Context':
        ctx = _lib.hv_open_pid(pid, int(allocator))
        if not ctx:
            err = _lib.hv_last_error(None)
            raise HeapVizError(Error(err))
        return Context(ctx)

    @staticmethod
    def open_core(path: str, allocator: Allocator = Allocator.GLIBC) -> 'Context':
        ctx = _lib.hv_open_core(path.encode(), int(allocator))
        if not ctx:
            err = _lib.hv_last_error(None)
            raise HeapVizError(Error(err))
        return Context(ctx)

    @staticmethod
    def open_vmcore(path: str, vmlinux: Optional[str] = None) -> 'Context':
        vmlinux_b = vmlinux.encode() if vmlinux else None
        ctx = _lib.hv_open_vmcore(path.encode(), vmlinux_b)
        if not ctx:
            err = _lib.hv_last_error(None)
            raise HeapVizError(Error(err))
        return Context(ctx)

    # glibc API
    def get_main_arena(self) -> Optional[Arena]:
        arena = _lib.hv_glibc_main_arena(self._ctx)
        if not arena:
            return None
        return self._wrap_arena(arena, 0, True)

    def get_thread_arena(self, index: int) -> Optional[Arena]:
        arena = _lib.hv_glibc_thread_arena(self._ctx, index)
        if not arena:
            return None
        return self._wrap_arena(arena, index, False)

    def get_arena_count(self) -> int:
        return _lib.hv_glibc_arena_count(self._ctx)

    def iter_arenas(self) -> Iterator[Arena]:
        count = self.get_arena_count()
        # Main arena
        main = self.get_main_arena()
        if main:
            yield main
        # Thread arenas
        for i in range(1, count):
            arena = self.get_thread_arena(i)
            if arena:
                yield arena

    def _wrap_arena(self, arena_ptr: HVArena, index: int, is_main: bool) -> Arena:
        chunks = []

        # Iterate chunks - this is simplified, real impl would use callbacks
        # For now, return empty list - would need callback infrastructure
        return Arena(index=index, addr=0, is_main=is_main, chunks=chunks)

    # Slab API
    def find_cache(self, name: str) -> Optional[SlabCache]:
        cache = _lib.hv_slab_find_cache(self._ctx, name.encode())
        if not cache:
            return None
        return self._wrap_cache(cache)

    def iter_caches(self) -> Iterator[SlabCache]:
        # Would need callback infrastructure
        return iter([])

    def _wrap_cache(self, cache_ptr: HVCache) -> SlabCache:
        name = _lib.hv_cache_name(cache_ptr).decode()
        obj_size = _lib.hv_cache_object_size(cache_ptr)
        addr = _lib.hv_cache_addr(cache_ptr)
        return SlabCache(name=name, addr=addr, object_size=obj_size, slabs=[])

    # Stats
    def collect_stats(self) -> Stats:
        stats_ptr = _lib.hv_stats_new()
        try:
            ret = _lib.hv_collect_stats(self._ctx, stats_ptr)
            if ret != 0:
                raise HeapVizError(Error.BACKEND, "Failed to collect stats")

            return Stats(
                total_arenas=_lib.hv_stats_total_arenas(stats_ptr),
                total_chunks=_lib.hv_stats_total_chunks(stats_ptr),
                free_chunks=_lib.hv_stats_free_chunks(stats_ptr),
                total_bytes=_lib.hv_stats_total_bytes(stats_ptr),
                free_bytes=_lib.hv_stats_free_bytes(stats_ptr),
                largest_free=_lib.hv_stats_largest_free(stats_ptr),
                slab_total_caches=_lib.hv_stats_slab_total_caches(stats_ptr),
                slab_total_slabs=_lib.hv_stats_slab_total_slabs(stats_ptr),
                slab_total_objects=_lib.hv_stats_slab_total_objects(stats_ptr),
                slab_free_objects=_lib.hv_stats_slab_free_objects(stats_ptr),
                slab_total_bytes=_lib.hv_stats_slab_total_bytes(stats_ptr),
                slab_used_bytes=_lib.hv_stats_slab_used_bytes(stats_ptr),
            )
        finally:
            _lib.hv_stats_free(stats_ptr)


def version() -> str:
    return _lib.hv_version().decode()


def api_version() -> int:
    return _lib.hv_api_version()


# Convenience functions
def analyze_pid(pid: int, allocator: Allocator = Allocator.GLIBC) -> Stats:
    """Quick analysis of a PID - returns stats."""
    with Context.open_pid(pid, allocator) as ctx:
        return ctx.collect_stats()


def analyze_core(path: str, allocator: Allocator = Allocator.GLIBC) -> Stats:
    with Context.open_core(path, allocator) as ctx:
        return ctx.collect_stats()


def analyze_vmcore(path: str, vmlinux: Optional[str] = None) -> Stats:
    with Context.open_vmcore(path, vmlinux) as ctx:
        return ctx.collect_stats()


# CLI entry point
def main():
    import argparse

    parser = argparse.ArgumentParser(description="heapviz Python API")
    parser.add_argument("-p", "--pid", type=int, help="PID to analyze")
    parser.add_argument("-c", "--core", help="Core dump file")
    parser.add_argument("-k", "--vmcore", help="Kernel vmcore file")
    parser.add_argument("-v", "--vmlinux", help="vmlinux path (for vmcore)")
    parser.add_argument("-a", "--allocator", choices=["glibc", "jemalloc", "slab"],
                        default="glibc", help="Allocator type")
    parser.add_argument("--json", action="store_true", help="Output JSON")

    args = parser.parse_args()

    allocator_map = {"glibc": Allocator.GLIBC, "jemalloc": Allocator.JEMALLOC, "slab": Allocator.SLAB}
    allocator = allocator_map[args.allocator]

    try:
        if args.pid:
            stats = analyze_pid(args.pid, allocator)
        elif args.core:
            stats = analyze_core(args.core, allocator)
        elif args.vmcore:
            stats = analyze_vmcore(args.vmcore, args.vmlinux)
        else:
            parser.error("One of --pid, --core, or --vmcore required")

        if args.json:
            import json
            print(json.dumps(stats.__dict__, indent=2))
        else:
            print(f"Heapviz {version()} - Analysis Results")
            print(f"  Total arenas:    {stats.total_arenas}")
            print(f"  Total chunks:    {stats.total_chunks}")
            print(f"  Free chunks:     {stats.free_chunks}")
            print(f"  Total bytes:     {stats.total_bytes:,} ({stats.total_bytes/1024/1024:.2f} MB)")
            print(f"  Free bytes:      {stats.free_bytes:,} ({stats.free_bytes/1024/1024:.2f} MB)")
            print(f"  Largest free:    {stats.largest_free:,}")
            if stats.slab_total_caches:
                print(f"  Slab caches:     {stats.slab_total_caches}")
                print(f"  Slab slabs:      {stats.slab_total_slabs}")
                print(f"  Slab objects:    {stats.slab_total_objects} (free: {stats.slab_free_objects})")
                print(f"  Slab bytes:      {stats.slab_total_bytes:,} (used: {stats.slab_used_bytes:,})")

    except HeapVizError as e:
        print(f"Error: {e}", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()