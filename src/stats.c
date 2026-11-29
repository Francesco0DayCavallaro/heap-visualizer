#include "../include/heapviz.h"
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

/* Need full struct definition for hv_context_t - defined in core.c */
struct hv_context {
    hv_allocator_t allocator;
    hv_backend_t backend;
    pid_t pid;
    int fd;
    uint8_t *mem_map;
    size_t mem_size;
    uint64_t base_addr;
    void *allocator_data;
    void *dwctx;
    void *vmcore;
    hv_error_t last_error;
};

/* ============================================================================
 * Extended Statistics Structures
 * ============================================================================*/

/* Forward declarations for stats collection callbacks */
static int collect_glibc_arena_stats(hv_arena_t *arena, void *user);
static void collect_jemalloc_stats(hv_context_t *ctx, hv_stats_t *stats);
static void collect_slab_stats(hv_context_t *ctx, hv_stats_t *stats);
static int count_chunk_stats(hv_chunk_t *chunk, void *user);
static int count_chunk_stats_small(hv_chunk_t *chunk, void *user);
static int count_chunk_stats_large(hv_chunk_t *chunk, void *user);
static int count_jemalloc_chunk_stats(hv_chunk_t *chunk, void *user);
static int collect_slab_cache_stats(hv_cache_t *cache, void *user);
static int collect_slab_slab_stats(hv_slab_t *slab, void *user);
static int count_slab_object_stats(hv_object_t *obj, void *user);

struct hv_stats {
    /* Common */
    size_t total_arenas;
    size_t total_chunks;
    size_t free_chunks;
    size_t total_bytes;
    size_t free_bytes;
    size_t largest_free;
    size_t mmap_regions;
    size_t mmap_bytes;

    /* glibc-specific */
    size_t fastbin_counts[10];
    size_t smallbin_counts[64];
    size_t largebin_counts[63];

    /* jemalloc-specific */
    size_t jemalloc_allocated;
    size_t jemalloc_active;
    size_t jemalloc_metadata;
    size_t jemalloc_mapped;
    size_t jemalloc_retained;

    /* Slab-specific */
    size_t slab_total_caches;
    size_t slab_total_slabs;
    size_t slab_partial_slabs;
    size_t slab_full_slabs;
    size_t slab_free_slabs;
    size_t slab_total_objects;
    size_t slab_free_objects;
    size_t slab_total_bytes;
    size_t slab_used_bytes;
};

hv_stats_t *hv_stats_new(void) {
    return calloc(1, sizeof(hv_stats_t));
}

void hv_stats_free(hv_stats_t *stats) {
    free(stats);
}

int hv_collect_stats(hv_context_t *ctx, hv_stats_t *stats) {
    if (!ctx || !stats) return -1;

    /* Reset */
    memset(stats, 0, sizeof(hv_stats_t));

    /* Dispatch by allocator */
    switch (ctx->allocator) {
        case HV_ALLOC_GLIBC: {
            hv_glibc_iterate_arenas(ctx, (hv_arena_cb)collect_glibc_arena_stats, stats);
            break;
        }
        case HV_ALLOC_JEMALLOC: {
            collect_jemalloc_stats(ctx, stats);
            break;
        }
        case HV_ALLOC_SLAB: {
            collect_slab_stats(ctx, stats);
            break;
        }
    }
    return 0;
}

/* Callback for glibc arena stats collection */
static int collect_glibc_arena_stats(hv_arena_t *arena, void *user) {
    hv_stats_t *stats = user;
    stats->total_arenas++;

    /* Iterate fastbins */
    for (int i = 0; i < 10; i++) {
        hv_glibc_iterate_fastbin(arena, i, (hv_chunk_cb)count_chunk_stats, stats);
    }

    /* Iterate unsorted bin */
    hv_bin_t *unsorted = hv_glibc_get_bin(arena, HV_GLIBC_BIN_UNSORTED, 0);
    if (unsorted) {
        hv_glibc_iterate_bin(unsorted, (hv_chunk_cb)count_chunk_stats, stats);
    }

    /* Iterate small bins */
    for (int i = 0; i < 62; i++) {
        hv_bin_t *bin = hv_glibc_get_bin(arena, HV_GLIBC_BIN_SMALL, i);
        if (bin) {
            hv_glibc_iterate_bin(bin, (hv_chunk_cb)count_chunk_stats_small, stats);
        }
    }

    /* Iterate large bins */
    for (int i = 0; i < 63; i++) {
        hv_bin_t *bin = hv_glibc_get_bin(arena, HV_GLIBC_BIN_LARGE, i);
        if (bin) {
            hv_glibc_iterate_bin(bin, (hv_chunk_cb)count_chunk_stats_large, stats);
        }
    }

    /* Top chunk */
    hv_chunk_t *top = hv_glibc_top_chunk(arena);
    if (top) {
        stats->total_chunks++;
        stats->total_bytes += hv_chunk_size(top);
        if (!hv_chunk_is_free(top)) {
            stats->free_chunks++;
            stats->free_bytes += hv_chunk_size(top);
            if (hv_chunk_size(top) > stats->largest_free)
                stats->largest_free = hv_chunk_size(top);
        }
    }

    return 0;
}

static int count_chunk_stats(hv_chunk_t *chunk, void *user) {
    hv_stats_t *stats = user;
    stats->total_chunks++;
    stats->total_bytes += hv_chunk_size(chunk);
    if (hv_chunk_is_free(chunk)) {
        stats->free_chunks++;
        stats->free_bytes += hv_chunk_size(chunk);
        if (hv_chunk_size(chunk) > stats->largest_free)
            stats->largest_free = hv_chunk_size(chunk);
    }
    return 0;
}

static int count_chunk_stats_small(hv_chunk_t *chunk, void *user) {
    hv_stats_t *stats = user;
    count_chunk_stats(chunk, user);
    size_t sz = hv_chunk_size(chunk);
    if (sz < 512) stats->smallbin_counts[sz / 8]++;
    return 0;
}

static int count_chunk_stats_large(hv_chunk_t *chunk, void *user) {
    hv_stats_t *stats = user;
    count_chunk_stats(chunk, user);
    size_t sz = hv_chunk_size(chunk);
    if (sz >= 512) stats->largebin_counts[(sz / 64) % 63]++;
    return 0;
}

/* ============================================================================
 * Jemalloc Stats Collection
 * ============================================================================/

static void collect_jemalloc_stats(hv_context_t *ctx, hv_stats_t *stats) {
    /* Get jemalloc-specific stats */
    typedef struct {
        size_t allocated;
        size_t active;
        size_t metadata;
        size_t mapped;
        size_t retained;
    } jemalloc_stats_t;

    /* This would call hv_jemalloc_get_stats if available */
    /* For now, iterate arenas and bins */
    size_t narenas = hv_jemalloc_arena_count(ctx);
    stats->total_arenas = narenas;

    for (size_t i = 0; i < narenas; i++) {
        hv_arena_t *arena = hv_jemalloc_arena(ctx, i);
        if (!arena) continue;

        /* Iterate bins */
        hv_jemalloc_iterate_bins(arena, (hv_chunk_cb)count_jemalloc_chunk_stats, stats);

        free(arena);
    }

    /* Get global stats if available */
    /* jemalloc_stats_t jstats; hv_jemalloc_get_stats(ctx, &jstats);
       stats->jemalloc_allocated = jstats.allocated; ... */
}

static int count_jemalloc_chunk_stats(hv_chunk_t *chunk, void *user) {
    hv_stats_t *stats = user;
    stats->total_chunks++;
    stats->total_bytes += hv_chunk_size(chunk);
    if (hv_chunk_is_free(chunk)) {
        stats->free_chunks++;
        stats->free_bytes += hv_chunk_size(chunk);
        if (hv_chunk_size(chunk) > stats->largest_free)
            stats->largest_free = hv_chunk_size(chunk);
    }
    return 0;
}

/* ============================================================================
 * Slab Stats Collection
 * ============================================================================/

static void collect_slab_stats(hv_context_t *ctx, hv_stats_t *stats) {
    hv_slab_iterate_caches(ctx, (hv_cache_cb)collect_slab_cache_stats, stats);
}

static int collect_slab_cache_stats(hv_cache_t *cache, void *user) {
    hv_stats_t *stats = user;
    stats->slab_total_caches++;

    size_t obj_size = hv_cache_object_size(cache);

    hv_cache_iterate_slabs(cache, (hv_slab_cb)collect_slab_slab_stats, stats);

    return 0;
}

static int collect_slab_slab_stats(hv_slab_t *slab, void *user) {
    hv_stats_t *stats = user;
    stats->slab_total_slabs++;

    if (hv_slab_is_partial(slab)) stats->slab_partial_slabs++;
    else if (hv_slab_is_full(slab)) stats->slab_full_slabs++;
    else stats->slab_free_slabs++;

    stats->slab_total_objects += hv_slab_objects(slab);
    stats->slab_free_objects += hv_slab_objects(slab) - hv_slab_inuse(slab);

    size_t obj_size = hv_cache_object_size(slab->cache);
    stats->slab_total_bytes += hv_slab_objects(slab) * obj_size;
    stats->slab_used_bytes += hv_slab_inuse(slab) * obj_size;

    /* Iterate objects for detailed stats */
    hv_slab_iterate_objects(slab, (hv_object_cb)count_slab_object_stats, stats);

    return 0;
}

static int count_slab_object_stats(hv_object_t *obj, void *user) {
    (void)obj; (void)user;
    return 0;
}

/* ============================================================================
 * Stats Accessors
 * ============================================================================/

size_t hv_stats_total_arenas(const hv_stats_t *stats) { return stats->total_arenas; }
size_t hv_stats_total_chunks(const hv_stats_t *stats) { return stats->total_chunks; }
size_t hv_stats_free_chunks(const hv_stats_t *stats) { return stats->free_chunks; }
size_t hv_stats_total_bytes(const hv_stats_t *stats) { return stats->total_bytes; }
size_t hv_stats_free_bytes(const hv_stats_t *stats) { return stats->free_bytes; }
size_t hv_stats_largest_free(const hv_stats_t *stats) { return stats->largest_free; }
size_t hv_stats_mmap_regions(const hv_stats_t *stats) { return stats->mmap_regions; }
size_t hv_stats_mmap_bytes(const hv_stats_t *stats) { return stats->mmap_bytes; }

size_t hv_stats_fastbin_count(const hv_stats_t *stats, size_t idx) {
    return (idx < 10) ? stats->fastbin_counts[idx] : 0;
}

size_t hv_stats_smallbin_count(const hv_stats_t *stats, size_t idx) {
    return (idx < 64) ? stats->smallbin_counts[idx] : 0;
}

size_t hv_stats_largebin_count(const hv_stats_t *stats, size_t idx) {
    return (idx < 63) ? stats->largebin_counts[idx] : 0;
}

/* Jemalloc */
size_t hv_stats_jemalloc_allocated(const hv_stats_t *stats) { return stats->jemalloc_allocated; }
size_t hv_stats_jemalloc_active(const hv_stats_t *stats) { return stats->jemalloc_active; }
size_t hv_stats_jemalloc_metadata(const hv_stats_t *stats) { return stats->jemalloc_metadata; }
size_t hv_stats_jemalloc_mapped(const hv_stats_t *stats) { return stats->jemalloc_mapped; }
size_t hv_stats_jemalloc_retained(const hv_stats_t *stats) { return stats->jemalloc_retained; }

/* Slab */
size_t hv_stats_slab_total_caches(const hv_stats_t *stats) { return stats->slab_total_caches; }
size_t hv_stats_slab_total_slabs(const hv_stats_t *stats) { return stats->slab_total_slabs; }
size_t hv_stats_slab_partial_slabs(const hv_stats_t *stats) { return stats->slab_partial_slabs; }
size_t hv_stats_slab_full_slabs(const hv_stats_t *stats) { return stats->slab_full_slabs; }
size_t hv_stats_slab_free_slabs(const hv_stats_t *stats) { return stats->slab_free_slabs; }
size_t hv_stats_slab_total_objects(const hv_stats_t *stats) { return stats->slab_total_objects; }
size_t hv_stats_slab_free_objects(const hv_stats_t *stats) { return stats->slab_free_objects; }
size_t hv_stats_slab_total_bytes(const hv_stats_t *stats) { return stats->slab_total_bytes; }
size_t hv_stats_slab_used_bytes(const hv_stats_t *stats) { return stats->slab_used_bytes; }