#ifndef HEAPVIZ_H
#define HEAPVIZ_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/types.h>

/* Cross-platform type definitions */
#if defined(_WIN32)
    #ifndef _SSIZE_T_DEFINED
    typedef intptr_t ssize_t;
    #define _SSIZE_T_DEFINED
    #endif
    typedef intptr_t pid_t;
    #ifndef _SIZE_T_DEFINED
    typedef unsigned long long size_t;
    #define _SIZE_T_DEFINED
    #endif
#else
    #include <sys/types.h>
    #include <unistd.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Types & Enums
 * ==========================================================================*/

typedef enum {
    HV_ALLOC_GLIBC    = 1,  // ptmalloc2 (glibc)
    HV_ALLOC_JEMALLOC = 2,  // jemalloc
    HV_ALLOC_SLAB     = 3,  // Linux kernel slab/slub
} hv_allocator_t;

typedef enum {
    HV_BACKEND_PTRACE   = 1,  // Live process via ptrace
    HV_BACKEND_CORE     = 2,  // ELF coredump
    HV_BACKEND_VMCORE   = 3,  // Kernel vmcore (kdump)
    HV_BACKEND_MEMFD    = 4,  // Memory file descriptor
} hv_backend_t;

typedef enum {
    HV_FMT_JSON     = 1,
    HV_FMT_GRAPHML  = 2,
    HV_FMT_SUMMARY  = 3,
    HV_FMT_RAW      = 4,  // Raw struct dump
} hv_format_t;

typedef enum {
    HV_OK           = 0,
    HV_ERR_NOMEM    = -1,
    HV_ERR_PERM     = -2,  // ptrace permission / root required
    HV_ERR_NOSYM    = -3,  // Missing debug symbols
    HV_ERR_PARSE    = -4,  // Structure parsing failed
    HV_ERR_VERSION  = -5,  // Unsupported allocator version
    HV_ERR_BACKEND  = -6,  // Backend error (ptrace, file read)
    HV_ERR_NOTFOUND = -7,  // Arena/cache/bin not found
} hv_error_t;

/* Forward declarations */
typedef struct hv_context   hv_context_t;
typedef struct hv_arena     hv_arena_t;
typedef struct hv_chunk     hv_chunk_t;
typedef struct hv_bin       hv_bin_t;
typedef struct hv_cache     hv_cache_t;
typedef struct hv_slab      hv_slab_t;
typedef struct hv_object    hv_object_t;
typedef struct hv_stats     hv_stats_t;

/* ============================================================================
 * Context Management
 * ==========================================================================*/

/* Open live process */
hv_context_t *hv_open_pid(pid_t pid, hv_allocator_t allocator);

/* Open coredump */
hv_context_t *hv_open_core(const char *path, hv_allocator_t allocator);

/* Open kernel vmcore */
hv_context_t *hv_open_vmcore(const char *path, const char *vmlinux_path);

/* Close context */
void hv_close(hv_context_t *ctx);

/* Get last error */
hv_error_t hv_last_error(const hv_context_t *ctx);
const char *hv_strerror(hv_error_t err);

/* ============================================================================
 * glibc malloc API
 * ==========================================================================*/

/* Get main arena */
hv_arena_t *hv_glibc_main_arena(hv_context_t *ctx);

/* Get thread arena by index */
hv_arena_t *hv_glibc_thread_arena(hv_context_t *ctx, size_t index);

/* Count thread arenas */
size_t hv_glibc_arena_count(hv_context_t *ctx);

/* Arena iteration */
typedef int (*hv_arena_cb)(hv_arena_t *arena, void *user);
void hv_glibc_iterate_arenas(hv_context_t *ctx, hv_arena_cb cb, void *user);

/* Bin types */
typedef enum {
    HV_GLIBC_BIN_FAST      = 0,
    HV_GLIBC_BIN_UNSORTED  = 1,
    HV_GLIBC_BIN_SMALL     = 2,
    HV_GLIBC_BIN_LARGE     = 3,
    HV_GLIBC_BIN_TCACHE    = 4,
} hv_glibc_bin_type_t;

/* Get bin by type and index */
hv_bin_t *hv_glibc_get_bin(hv_arena_t *arena, hv_glibc_bin_type_t type, size_t idx);

/* Chunk iteration */
typedef int (*hv_chunk_cb)(hv_chunk_t *chunk, void *user);
void hv_glibc_iterate_chunks(hv_arena_t *arena, hv_chunk_cb cb, void *user);
void hv_glibc_iterate_bin(hv_bin_t *bin, hv_chunk_cb cb, void *user);
void hv_glibc_iterate_fastbin(hv_arena_t *arena, size_t idx, hv_chunk_cb cb, void *user);
void hv_glibc_iterate_tcache(hv_arena_t *arena, hv_chunk_cb cb, void *user);

/* Top chunk / mmap regions */
hv_chunk_t *hv_glibc_top_chunk(hv_arena_t *arena);
void hv_glibc_iterate_mmap(hv_arena_t *arena, hv_chunk_cb cb, void *user);

/* Chunk metadata */
uint64_t hv_chunk_addr(const hv_chunk_t *chunk);
size_t hv_chunk_size(const hv_chunk_t *chunk);
int hv_chunk_is_free(const hv_chunk_t *chunk);
int hv_chunk_is_mmap(const hv_chunk_t *chunk);
int hv_chunk_is_arena(const hv_chunk_t *chunk);
uint64_t hv_chunk_fd(const hv_chunk_t *chunk);  // Forward pointer (if free)
uint64_t hv_chunk_bk(const hv_chunk_t *chunk);  // Backward pointer (if free)

/* ============================================================================
 * jemalloc API
 * ==========================================================================*/

/* Arena count */
size_t hv_jemalloc_arena_count(hv_context_t *ctx);

/* Get arena by index */
hv_arena_t *hv_jemalloc_arena(hv_context_t *ctx, size_t index);

/* Arena metadata */
uint64_t hv_jemalloc_arena_addr(const hv_arena_t *arena);
size_t hv_jemalloc_arena_nbins(const hv_arena_t *arena);

/* Bin iteration */
hv_bin_t *hv_jemalloc_bin(hv_arena_t *arena, size_t bin_index);
void hv_jemalloc_iterate_bins(hv_arena_t *arena, hv_chunk_cb cb, void *user);

/* Extents / chunks */
void hv_jemalloc_iterate_extents(hv_arena_t *arena, hv_chunk_cb cb, void *user);

/* Tcache */
void hv_jemalloc_iterate_tcache(hv_context_t *ctx, hv_chunk_cb cb, void *user);

/* ============================================================================
 * Kernel Slab API
 * ==========================================================================*/

/* Find cache by name (e.g., "kmalloc-256", "dentry", "inode_cache") */
hv_cache_t *hv_slab_find_cache(hv_context_t *ctx, const char *name);

/* Iterate all caches */
typedef int (*hv_cache_cb)(hv_cache_t *cache, void *user);
void hv_slab_iterate_caches(hv_context_t *ctx, hv_cache_cb cb, void *user);

/* Cache metadata */
const char *hv_cache_name(const hv_cache_t *cache);
size_t hv_cache_object_size(const hv_cache_t *cache);
size_t hv_cache_slab_order(const hv_cache_t *cache);
unsigned int hv_cache_flags(const hv_cache_t *cache);
uint64_t hv_cache_addr(const hv_cache_t *cache);

/* Slab iteration within cache */
typedef int (*hv_slab_cb)(hv_slab_t *slab, void *user);
void hv_cache_iterate_slabs(hv_cache_t *cache, hv_slab_cb cb, void *user);

/* Slab metadata */
uint64_t hv_slab_addr(const hv_slab_t *slab);
int hv_slab_is_partial(const hv_slab_t *slab);
int hv_slab_is_full(const hv_slab_t *slab);
int hv_slab_is_free(const hv_slab_t *slab);
size_t hv_slab_inuse(const hv_slab_t *slab);
size_t hv_slab_objects(const hv_slab_t *slab);

/* Object iteration within slab */
typedef int (*hv_object_cb)(hv_object_t *obj, void *user);
void hv_slab_iterate_objects(hv_slab_t *slab, hv_object_cb cb, void *user);

/* Object metadata */
uint64_t hv_object_addr(const hv_object_t *obj);
int hv_object_is_free(const hv_object_t *obj);
uint64_t hv_object_freelist_next(const hv_object_t *obj);

/* Per-CPU caches (SLUB) */
void hv_slab_iterate_cpu_slabs(hv_cache_t *cache, hv_slab_cb cb, void *user);

/* ============================================================================
 * Statistics
 * ==========================================================================*/

hv_stats_t *hv_stats_new(void);
void hv_stats_free(hv_stats_t *stats);

/* Collect stats from context */
int hv_collect_stats(hv_context_t *ctx, hv_stats_t *stats);

/* Stats accessors */
size_t hv_stats_total_arenas(const hv_stats_t *stats);
size_t hv_stats_total_chunks(const hv_stats_t *stats);
size_t hv_stats_free_chunks(const hv_stats_t *stats);
size_t hv_stats_total_bytes(const hv_stats_t *stats);
size_t hv_stats_free_bytes(const hv_stats_t *stats);
size_t hv_stats_largest_free(const hv_stats_t *stats);
size_t hv_stats_mmap_regions(const hv_stats_t *stats);
size_t hv_stats_mmap_bytes(const hv_stats_t *stats);

/* Per-bin stats (glibc) */
size_t hv_stats_fastbin_count(const hv_stats_t *stats, size_t idx);
size_t hv_stats_smallbin_count(const hv_stats_t *stats, size_t idx);
size_t hv_stats_largebin_count(const hv_stats_t *stats, size_t idx);

/* ============================================================================
 * Output
 * ==========================================================================*/

typedef struct hv_output_opts {
    hv_format_t format;
    FILE *out;              // NULL = stdout
    int pretty;             // Pretty print JSON/GraphML
    int include_metadata;   // Include addresses, sizes, flags
    int include_data;       // Include chunk/user data (hex dump)
    size_t data_limit;      // Max bytes per chunk (0 = unlimited)
} hv_output_opts_t;

/* Default options */
extern const hv_output_opts_t hv_default_output_opts;

/* Dump arena/cache to output */
int hv_dump_arena(hv_arena_t *arena, const hv_output_opts_t *opts);
int hv_dump_cache(hv_cache_t *cache, const hv_output_opts_t *opts);
int hv_dump_stats(hv_stats_t *stats, const hv_output_opts_t *opts);

/* ============================================================================
 * Symbol Resolution (Internal but exposed for advanced use)
 * ==========================================================================*/

/* Resolve symbol in target process / vmcore */
uint64_t hv_resolve_symbol(hv_context_t *ctx, const char *name);

/* Read memory from target */
ssize_t hv_read_mem(hv_context_t *ctx, uint64_t addr, void *buf, size_t len);

/* Free cache (for slab allocator) */
void hv_cache_free(hv_cache_t *cache);

/* ============================================================================
 * DWARF Integration (for allocator backends)
 * ==========================================================================*/

/* Get DWARF context from hv_context */
void *hv_dwctx_get(hv_context_t *ctx);

/* DWARF offset/size queries (implemented in dwarf.c) */
size_t dw_offsetof(void *dwctx, const char *struct_name, const char *member);
size_t dw_sizeof(void *dwctx, const char *type_name);

/* ============================================================================
 * Version
 * ==========================================================================*/

const char *hv_version(void);
int hv_api_version(void);  // Major * 10000 + Minor * 100 + Patch

#ifdef __cplusplus
}
#endif

#endif /* HEAPVIZ_H */