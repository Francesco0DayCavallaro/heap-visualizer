#include "../../include/heapviz.h"
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * jemalloc Arena Structures (5.x)
 * ============================================================================

 * Key structures:
 *   struct arena_t {
 *       malloc_mutex_t lock;
 *       extent_hooks_t extent_hooks;
 *       base_t base;
 *       ctl_arena_stats_t stats;
 *       bin_t bins[NBINS];
 *       tcache_t *tcache;
 *       extent_hooks_t *extent_hooks;
 *       rtree_t *rtree;           // extent -> metadata mapping
 *   }
 *
 *   struct bin_t {
 *       malloc_mutex_t lock;
 *       rtree_t *runs;
 *       extent_t *nonfull;
 *       extent_t *full;
 *       bin_stats_t stats;
 *   }
 *
 *   struct extent_t {
 *       uintptr_t addr;
 *       size_t size;
 *       extent_state_t state;
 *       szind_t szind;
 *       ... // various metadata
 *   }
 *
 *   struct tcache_t {
 *       tcache_bin_t tbins[TCACHE_NBINS];
 *   }
 *
 *   struct tcache_bin_t {
 *       unsigned lg_fill_div;
 *       unsigned low_water;
 *       unsigned ncached;
 *       void **avail;
 *   }
*/

/* ============================================================================
 * Offsets (jemalloc 5.x) - Runtime resolved via DWARF
 * ============================================================================/

typedef struct {
    size_t arena_size;
    size_t bin_size;
    size_t extent_size;
    size_t tcache_size;
    size_t tcache_bin_size;

    size_t off_arena_lock;
    size_t off_arena_bins;
    size_t off_arena_extent_hooks;
    size_t off_arena_tcache;
    size_t off_arena_rtree;
    size_t off_arena_stats;

    size_t off_bin_lock;
    size_t off_bin_runs;
    size_t off_bin_nonfull;
    size_t off_bin_full;
    size_t off_bin_stats;

    size_t off_extent_addr;
    size_t off_extent_size;
    size_t off_extent_state;
    size_t off_extent_szind;
    size_t off_extent_slab_next;
    size_t off_extent_slab_prev;

    size_t off_tcache_bins;
    size_t off_tcache_bin_lg_fill_div;
    size_t off_tcache_bin_low_water;
    size_t off_tcache_bin_ncached;
    size_t off_tcache_bin_avail;

    /* Constants */
    size_t nbins;
    size_t n_tcache_bins;
} jemalloc_offsets_t;

/* ============================================================================
 * Arena Object
 * ============================================================================/

struct hv_arena {
    hv_context_t *ctx;
    jemalloc_offsets_t *offs;
    uint64_t addr;
    size_t index;
};

/* ============================================================================
 * Offset Resolution (DWARF-backed)
 * ============================================================================/

static jemalloc_offsets_t *resolve_jemalloc_offsets(hv_context_t *ctx) {
    jemalloc_offsets_t *offs = calloc(1, sizeof(jemalloc_offsets_t));
    if (!offs) return NULL;

    /* Try DWARF if available */
    extern void *hv_dwctx_get(hv_context_t *ctx);
    void *dwctx = hv_dwctx_get(ctx);
    if (dwctx) {
        /* Use DWARF to get actual sizes */
        extern size_t dw_sizeof(void *dwctx, const char *name);
        extern size_t dw_offsetof(void *dwctx, const char *struct_name, const char *member);

        offs->arena_size = dw_sizeof(dwctx, "arena_t");
        offs->bin_size = dw_sizeof(dwctx, "bin_t");
        offs->extent_size = dw_sizeof(dwctx, "extent_t");
        offs->tcache_size = dw_sizeof(dwctx, "tcache_t");
        offs->tcache_bin_size = dw_sizeof(dwctx, "tcache_bin_t");

        offs->off_arena_bins = dw_offsetof(dwctx, "arena_t", "bins");
        offs->off_arena_tcache = dw_offsetof(dwctx, "arena_t", "tcache");
        offs->off_arena_rtree = dw_offsetof(dwctx, "arena_t", "rtree");
        offs->off_arena_extent_hooks = dw_offsetof(dwctx, "arena_t", "extent_hooks");
        offs->off_arena_stats = dw_offsetof(dwctx, "arena_t", "stats");

        offs->off_bin_lock = dw_offsetof(dwctx, "bin_t", "lock");
        offs->off_bin_runs = dw_offsetof(dwctx, "bin_t", "runs");
        offs->off_bin_nonfull = dw_offsetof(dwctx, "bin_t", "nonfull");
        offs->off_bin_full = dw_offsetof(dwctx, "bin_t", "full");
        offs->off_bin_stats = dw_offsetof(dwctx, "bin_t", "stats");

        offs->off_extent_addr = dw_offsetof(dwctx, "extent_t", "addr");
        offs->off_extent_size = dw_offsetof(dwctx, "extent_t", "size");
        offs->off_extent_state = dw_offsetof(dwctx, "extent_t", "state");
        offs->off_extent_szind = dw_offsetof(dwctx, "extent_t", "szind");
        offs->off_extent_slab_next = dw_offsetof(dwctx, "extent_t", "slab_next");
        offs->off_extent_slab_prev = dw_offsetof(dwctx, "extent_t", "slab_prev");

        offs->off_tcache_bins = dw_offsetof(dwctx, "tcache_t", "tbins");
        offs->off_tcache_bin_ncached = dw_offsetof(dwctx, "tcache_bin_t", "ncached");
        offs->off_tcache_bin_avail = dw_offsetof(dwctx, "tcache_bin_t", "avail");

        offs->nbins = 256;  // NBINS
        offs->n_tcache_bins = 64;  // TCACHE_NBINS
    } else {
        /* Fallback hardcoded offsets for jemalloc 5.2+ x86_64 */
        offs->arena_size = 0x1000;
        offs->bin_size = 0x80;
        offs->extent_size = 0x60;
        offs->tcache_size = 0x200;
        offs->tcache_bin_size = 0x10;

        offs->off_arena_bins = 0x100;
        offs->off_arena_tcache = 0x800;
        offs->off_arena_rtree = 0x900;
        offs->off_arena_extent_hooks = 0x908;
        offs->off_arena_stats = 0x910;

        offs->off_bin_lock = 0x0;
        offs->off_bin_runs = 0x10;
        offs->off_bin_nonfull = 0x18;
        offs->off_bin_full = 0x20;
        offs->off_bin_stats = 0x28;

        offs->off_extent_addr = 0x0;
        offs->off_extent_size = 0x8;
        offs->off_extent_state = 0x10;
        offs->off_extent_szind = 0x14;
        offs->off_extent_slab_next = 0x18;
        offs->off_extent_slab_prev = 0x20;

        offs->off_tcache_bins = 0x0;
        offs->off_tcache_bin_ncached = 0x0;
        offs->off_tcache_bin_avail = 0x8;

        offs->nbins = 256;
        offs->n_tcache_bins = 64;
    }

    return offs;
}

/* ============================================================================
 * Arena API
 * ============================================================================/

size_t hv_jemalloc_arena_count(hv_context_t *ctx) {
    /* jemalloc has fixed number of arenas (typically 4 * ncpus) */
    uint64_t narenas_addr = hv_resolve_symbol(ctx, "narenas");
    if (narenas_addr) {
        unsigned narenas = 0;
        hv_read_mem(ctx, narenas_addr, &narenas, 4);
        return narenas;
    }
    return 4;  // Default fallback
}

hv_arena_t *hv_jemalloc_arena(hv_context_t *ctx, size_t index) {
    jemalloc_offsets_t *offs = resolve_jemalloc_offsets(ctx);
    if (!offs) return NULL;

    uint64_t arenas_addr = hv_resolve_symbol(ctx, "arenas");
    if (arenas_addr == 0) {
        free(offs);
        return NULL;
    }

    uint64_t arena_ptr = 0;
    if (hv_read_mem(ctx, arenas_addr + index * 8, &arena_ptr, 8) != 8 || arena_ptr == 0) {
        free(offs);
        return NULL;
    }

    hv_arena_t *arena = calloc(1, sizeof(hv_arena_t));
    arena->ctx = ctx;
    arena->offs = offs;
    arena->addr = arena_ptr;
    arena->index = index;
    return arena;
}

uint64_t hv_jemalloc_arena_addr(const hv_arena_t *arena) {
    return arena->addr;
}

size_t hv_jemalloc_arena_nbins(const hv_arena_t *arena) {
    return arena->offs->nbins;
}

/* ============================================================================
 * Bin Access
 * ============================================================================/

struct hv_bin {
    hv_arena_t *arena;
    size_t index;
    uint64_t addr;
};

hv_bin_t *hv_jemalloc_bin(hv_arena_t *arena, size_t bin_index) {
    jemalloc_offsets_t *offs = arena->offs;
    if (bin_index >= offs->nbins) return NULL;

    uint64_t bin_addr = arena->addr + offs->off_arena_bins + bin_index * offs->bin_size;

    hv_bin_t *bin = calloc(1, sizeof(hv_bin_t));
    bin->arena = arena;
    bin->index = bin_index;
    bin->addr = bin_addr;
    return bin;
}

void hv_jemalloc_iterate_bins(hv_arena_t *arena, hv_chunk_cb cb, void *user) {
    jemalloc_offsets_t *offs = arena->offs;

    for (size_t i = 0; i < offs->nbins; i++) {
        hv_bin_t *bin = hv_jemalloc_bin(arena, i);
        if (!bin) continue;

        /* Get nonfull extent list */
        uint64_t nonfull = 0;
        hv_read_mem(arena->ctx, bin->addr + offs->off_bin_nonfull, &nonfull, 8);

        if (nonfull) {
            /* Traverse extent list */
            uint64_t extent = nonfull;
            while (extent) {
                /* Create fake chunk for extent */
                hv_chunk_t chunk = {
                    .arena = arena,
                    .addr = 0,
                    .size = 0,
                    .in_use = 1,
                    .is_mmap = 0,
                    .is_arena_chunk = 1,
                };

                hv_read_mem(arena->ctx, extent + offs->off_extent_addr, &chunk.addr, 8);
                hv_read_mem(arena->ctx, extent + offs->off_extent_size, &chunk.size, 8);

                if (cb(&chunk, user) != 0) {
                    free(bin);
                    return;
                }

                /* Next extent in slab list */
                uint64_t next = 0;
                hv_read_mem(arena->ctx, extent + offs->off_extent_slab_next, &next, 8);
                extent = next;
            }
        }

        free(bin);
    }
}

/* ============================================================================
 * Extents (via rtree)
 * ============================================================================/

void hv_jemalloc_iterate_extents(hv_arena_t *arena, hv_chunk_cb cb, void *user) {
    jemalloc_offsets_t *offs = arena->offs;
    hv_context_t *ctx = arena->ctx;

    /* Get rtree pointer */
    uint64_t rtree = 0;
    hv_read_mem(ctx, arena->addr + offs->off_arena_rtree, &rtree, 8);
    if (!rtree) return;

    /* rtree structure (jemalloc 5.x):
     * struct rtree_t {
     *     rtree_node_elm_t *root;
     *     unsigned level;
     * };
     *
     * We need to walk the rtree to find all extents.
     * Simplified approach: iterate known extent list via bins first,
     * then fall back to rtree walk if needed. */

    /* For now, use the bin iteration to find extents */
    /* This is a partial implementation - full rtree walk is complex */

    size_t nbins = offs->nbins;
    for (size_t i = 0; i < nbins; i++) {
        hv_bin_t *bin = hv_jemalloc_bin(arena, i);
        if (!bin) continue;

        uint64_t nonfull = 0;
        hv_read_mem(ctx, bin->addr + offs->off_bin_nonfull, &nonfull, 8);

        if (nonfull) {
            uint64_t extent = nonfull;
            while (extent) {
                hv_chunk_t chunk = {
                    .arena = arena,
                    .addr = 0,
                    .size = 0,
                    .in_use = 1,
                    .is_mmap = 0,
                    .is_arena_chunk = 1,
                };

                hv_read_mem(ctx, extent + offs->off_extent_addr, &chunk.addr, 8);
                hv_read_mem(ctx, extent + offs->off_extent_size, &chunk.size, 8);

                if (cb(&chunk, user) != 0) {
                    free(bin);
                    return;
                }

                uint64_t next = 0;
                hv_read_mem(ctx, extent + offs->off_extent_slab_next, &next, 8);
                extent = next;
            }
        }

        /* Also check full list */
        uint64_t full = 0;
        hv_read_mem(ctx, bin->addr + offs->off_bin_full, &full, 8);

        if (full) {
            uint64_t extent = full;
            while (extent) {
                hv_chunk_t chunk = {
                    .arena = arena,
                    .addr = 0,
                    .size = 0,
                    .in_use = 1,
                    .is_mmap = 0,
                    .is_arena_chunk = 1,
                };

                hv_read_mem(ctx, extent + offs->off_extent_addr, &chunk.addr, 8);
                hv_read_mem(ctx, extent + offs->off_extent_size, &chunk.size, 8);

                if (cb(&chunk, user) != 0) {
                    free(bin);
                    return;
                }

                uint64_t next = 0;
                hv_read_mem(ctx, extent + offs->off_extent_slab_next, &next, 8);
                extent = next;
            }
        }

        free(bin);
    }
}

/* ============================================================================
 * Tcache (Thread Cache)
 * ============================================================================/

void hv_jemalloc_iterate_tcache(hv_context_t *ctx, hv_chunk_cb cb, void *user) {
    jemalloc_offsets_t *offs = resolve_jemalloc_offsets(ctx);
    if (!offs) return;

    /* tcache is in thread-local storage */
    /* Symbol: tcache_tls (TLS variable) */
    uint64_t tcache_tls = hv_resolve_symbol(ctx, "tcache_tls");
    if (!tcache_tls) {
        free(offs);
        return;
    }

    /* For each thread, tcache_tls points to tcache_t* */
    /* This requires iterating threads - simplified to main thread */
    uint64_t tcache_ptr = 0;
    hv_read_mem(ctx, tcache_tls, &tcache_ptr, 8);
    if (!tcache_ptr) {
        free(offs);
        return;
    }

    /* Iterate tcache bins */
    for (size_t i = 0; i < offs->n_tcache_bins; i++) {
        uint64_t bin_addr = tcache_ptr + offs->off_tcache_bins + i * offs->tcache_bin_size;

        unsigned ncached = 0;
        hv_read_mem(ctx, bin_addr + offs->off_tcache_bin_ncached, &ncached, 4);

        if (ncached > 0) {
            uint64_t avail = 0;
            hv_read_mem(ctx, bin_addr + offs->off_tcache_bin_avail, &avail, 8);

            for (unsigned j = 0; j < ncached; j++) {
                uint64_t chunk_addr = 0;
                hv_read_mem(ctx, avail + j * 8, &chunk_addr, 8);
                if (!chunk_addr) break;

                hv_chunk_t chunk = {
                    .arena = NULL,
                    .addr = chunk_addr,
                    .size = 0,  // Would need szind -> size mapping
                    .in_use = 0,
                    .is_mmap = 0,
                    .is_arena_chunk = 0,
                };

                if (cb(&chunk, user) != 0) {
                    free(offs);
                    return;
                }
            }
        }
    }

    free(offs);
}

/* ============================================================================
 * Jemalloc Stats
 * ============================================================================/

typedef struct {
    size_t allocated;
    size_t active;
    size_t metadata;
    size_t resident;
    size_t mapped;
    size_t retained;
} jemalloc_stats_t;

int hv_jemalloc_get_stats(hv_context_t *ctx, jemalloc_stats_t *stats) {
    memset(stats, 0, sizeof(*stats));

    /* Get stats from each arena */
    size_t narenas = hv_jemalloc_arena_count(ctx);
    for (size_t i = 0; i < narenas; i++) {
        hv_arena_t *arena = hv_jemalloc_arena(ctx, i);
        if (!arena) continue;

        jemalloc_offsets_t *offs = arena->offs;
        uint64_t stats_addr = arena->addr + offs->off_arena_stats;

        /* arena_stats_t has allocated, active, metadata, etc. */
        size_t allocated = 0, active = 0, metadata = 0, mapped = 0;
        hv_read_mem(arena->ctx, stats_addr + 0, &allocated, 8);
        hv_read_mem(arena->ctx, stats_addr + 8, &active, 8);
        hv_read_mem(arena->ctx, stats_addr + 16, &metadata, 8);
        hv_read_mem(arena->ctx, stats_addr + 24, &mapped, 8);

        stats->allocated += allocated;
        stats->active += active;
        stats->metadata += metadata;
        stats->mapped += mapped;
    }

    return 0;
}

/* hv_dwctx_get is implemented in core.c - extern declaration in heapviz.h */