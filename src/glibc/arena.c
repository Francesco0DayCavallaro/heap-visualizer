#include "../../include/heapviz.h"
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * glibc malloc (ptmalloc2) Arena Structures
 * ============================================================================

   struct malloc_chunk {
     INTERNAL_SIZE_T      mchunk_prev_size;  // Size of previous chunk (if free)
     INTERNAL_SIZE_T      mchunk_size;       // Size in bytes, including overhead
     struct malloc_chunk *fd;                // double links -- used only if free
     struct malloc_chunk *bk;
     // Only used for large blocks:
     struct malloc_chunk *fd_nextsize;
     struct malloc_chunk *bk_nextsize;
   };

   struct malloc_state {
     mutex_t mutex;                    // Mutex for this arena
     int flags;                        // Flags
     mfastbinptr fastbinsY[NFASTBINS]; // Fastbins
     mchunkptr top;                    // Top chunk
     mchunkptr last_remainder;         // Last remainder from splitting
     mchunkptr bins[NBINS * 2 - 2];    // Normal bins (unsorted + small + large)
     unsigned int binmap[BINMAPSIZE];  // Bitmap of non-empty bins
     struct malloc_state *next;        // Next arena
     struct malloc_state *next_free;   // Next free arena
     size_t attached_threads;          // Number of attached threads
     struct malloc_state *prev;        // Previous arena (for thread arenas)
     size_t system_mem;                // Total system memory allocated
     size_t max_system_mem;            // Max system memory
     // ... more fields in newer glibc
   };

   struct heap_info {
     mstate ar_ptr;                    // Arena for this heap
     struct heap_info *prev;           // Previous heap
     size_t size;                      // Current size in bytes
     size_t mprotect_size;             // Size protected by mprotect
     char pad[...];                    // Padding for alignment
   };
*/

/* ============================================================================
 * Offsets (glibc 2.27-2.40) - Runtime resolved via symbol lookup
 * ============================================================================

 * Key symbols:
 *   main_arena          - struct malloc_state (non-threaded)
 *   thread_arena        - thread-local pointer to arena
 *   mp_                 - struct malloc_par (tunables)
 *   __libc_malloc_state - for malloc_state size
 *
 * Offsets vary by glibc version and arch. Real implementation resolves
 * via DWARF or known offsets table.
*/

typedef struct {
    uint64_t main_arena_addr;
    uint64_t mp_addr;
    size_t malloc_state_size;
    size_t malloc_chunk_size;
    size_t heap_info_size;

    /* malloc_state offsets */
    size_t off_mutex;
    size_t off_flags;
    size_t off_fastbins;
    size_t off_top;
    size_t off_last_remainder;
    size_t off_bins;
    size_t off_binmap;
    size_t off_next;
    size_t off_attached_threads;
    size_t off_system_mem;

    /* malloc_chunk offsets */
    size_t off_prev_size;
    size_t off_size;
    size_t off_fd;
    size_t off_bk;
    size_t off_fd_nextsize;
    size_t off_bk_nextsize;

    /* heap_info offsets */
    size_t off_ar_ptr;
    size_t off_prev;
    size_t off_heap_size;
    size_t off_mprotect_size;

    /* Constants */
    int nfastbins;
    int nbins;
    int binmap_size;
} glibc_offsets_t;

/* ============================================================================
 * Arena Object
 * ============================================================================/

struct hv_arena {
    hv_context_t *ctx;
    glibc_offsets_t *offs;
    uint64_t addr;        // Address of malloc_state
    int is_main;
    int index;            // Thread arena index
};

/* ============================================================================
 * Offset Resolution
 * ============================================================================/

static glibc_offsets_t *resolve_offsets(hv_context_t *ctx) {
    glibc_offsets_t *offs = calloc(1, sizeof(glibc_offsets_t));
    if (!offs) return NULL;

    /* Resolve main_arena address */
    offs->main_arena_addr = hv_resolve_symbol(ctx, "main_arena");
    offs->mp_addr = hv_resolve_symbol(ctx, "mp_");

    /* Try DWARF if available */
    void *dwctx = hv_dwctx_get(ctx);
    if (dwctx) {
        extern size_t dw_offsetof(void *dwctx, const char *struct_name, const char *member);
        extern size_t dw_sizeof(void *dwctx, const char *name);

        offs->malloc_state_size = dw_sizeof(dwctx, "malloc_state");
        offs->malloc_chunk_size = dw_sizeof(dwctx, "malloc_chunk");
        offs->heap_info_size = dw_sizeof(dwctx, "heap_info");

        offs->off_mutex = dw_offsetof(dwctx, "malloc_state", "mutex");
        offs->off_flags = dw_offsetof(dwctx, "malloc_state", "flags");
        offs->off_fastbins = dw_offsetof(dwctx, "malloc_state", "fastbinsY");
        offs->off_top = dw_offsetof(dwctx, "malloc_state", "top");
        offs->off_last_remainder = dw_offsetof(dwctx, "malloc_state", "last_remainder");
        offs->off_bins = dw_offsetof(dwctx, "malloc_state", "bins");
        offs->off_binmap = dw_offsetof(dwctx, "malloc_state", "binmap");
        offs->off_next = dw_offsetof(dwctx, "malloc_state", "next");
        offs->off_attached_threads = dw_offsetof(dwctx, "malloc_state", "attached_threads");
        offs->off_system_mem = dw_offsetof(dwctx, "malloc_state", "system_mem");

        offs->off_prev_size = dw_offsetof(dwctx, "malloc_chunk", "prev_size");
        offs->off_size = dw_offsetof(dwctx, "malloc_chunk", "size");
        offs->off_fd = dw_offsetof(dwctx, "malloc_chunk", "fd");
        offs->off_bk = dw_offsetof(dwctx, "malloc_chunk", "bk");
        offs->off_fd_nextsize = dw_offsetof(dwctx, "malloc_chunk", "fd_nextsize");
        offs->off_bk_nextsize = dw_offsetof(dwctx, "malloc_chunk", "bk_nextsize");

        offs->off_ar_ptr = dw_offsetof(dwctx, "heap_info", "ar_ptr");
        offs->off_prev = dw_offsetof(dwctx, "heap_info", "prev");
        offs->off_heap_size = dw_offsetof(dwctx, "heap_info", "size");
        offs->off_mprotect_size = dw_offsetof(dwctx, "heap_info", "mprotect_size");

        offs->nfastbins = 10;  // NFASTBINS
        offs->nbins = 128;     // NBINS
        offs->binmap_size = 4; // BINMAPSIZE
    } else {
        /* Architecture-specific defaults (x86_64, glibc 2.31+) */
        offs->malloc_state_size = 0x4b0;   // Approximate
        offs->malloc_chunk_size = 0x20;    // 32 bytes on 64-bit
        offs->heap_info_size = 0x40;

        offs->off_mutex = 0x0;
        offs->off_flags = 0x38;
        offs->off_fastbins = 0x40;
        offs->off_top = 0x80;
        offs->off_last_remainder = 0x88;
        offs->off_bins = 0x90;
        offs->off_binmap = 0x490;
        offs->off_next = 0x4b0;
        offs->off_attached_threads = 0x4b8;
        offs->off_system_mem = 0x4c0;

        offs->off_prev_size = 0x0;
        offs->off_size = 0x8;
        offs->off_fd = 0x10;
        offs->off_bk = 0x18;
        offs->off_fd_nextsize = 0x20;
        offs->off_bk_nextsize = 0x28;

        offs->off_ar_ptr = 0x0;
        offs->off_prev = 0x8;
        offs->off_heap_size = 0x10;
        offs->off_mprotect_size = 0x18;

        offs->nfastbins = 10;
        offs->nbins = 128;
        offs->binmap_size = 4;
    }

    return offs;
}

/* ============================================================================
 * Arena Accessors
 * ============================================================================/

hv_arena_t *hv_glibc_main_arena(hv_context_t *ctx) {
    glibc_offsets_t *offs = resolve_offsets(ctx);
    if (!offs || offs->main_arena_addr == 0) {
        free(offs);
        return NULL;
    }

    hv_arena_t *arena = calloc(1, sizeof(hv_arena_t));
    arena->ctx = ctx;
    arena->offs = offs;
    arena->addr = offs->main_arena_addr;
    arena->is_main = 1;
    arena->index = 0;
    return arena;
}

hv_arena_t *hv_glibc_thread_arena(hv_context_t *ctx, size_t index) {
    /* Thread arenas linked via next pointer from main_arena */
    hv_arena_t *main = hv_glibc_main_arena(ctx);
    if (!main) return NULL;

    glibc_offsets_t *offs = main->offs;
    uint64_t next = main->addr + offs->off_next;

    for (size_t i = 0; i <= index; i++) {
        if (next == 0) {
            free(main);
            return NULL;
        }
        if (i == index) {
            hv_arena_t *arena = calloc(1, sizeof(hv_arena_t));
            arena->ctx = ctx;
            arena->offs = offs;
            arena->addr = next;
            arena->is_main = 0;
            arena->index = index;
            free(main);
            return arena;
        }
        /* Read next pointer */
        uint64_t next_addr;
        hv_read_mem(ctx, next + offs->off_next, &next_addr, sizeof(next_addr));
        next = next_addr;
    }
    free(main);
    return NULL;
}

size_t hv_glibc_arena_count(hv_context_t *ctx) {
    hv_arena_t *main = hv_glibc_main_arena(ctx);
    if (!main) return 0;

    glibc_offsets_t *offs = main->offs;
    size_t count = 1;  // main arena
    uint64_t next = main->addr + offs->off_next;

    while (next != 0) {
        count++;
        uint64_t next_addr;
        if (hv_read_mem(ctx, next + offs->off_next, &next_addr, sizeof(next_addr)) != sizeof(next_addr))
            break;
        next = next_addr;
    }
    return count;
}

void hv_glibc_iterate_arenas(hv_context_t *ctx, hv_arena_cb cb, void *user) {
    hv_arena_t *main = hv_glibc_main_arena(ctx);
    if (!main) return;

    glibc_offsets_t *offs = main->offs;
    uint64_t curr = main->addr;
    int idx = 0;

    while (curr != 0) {
        hv_arena_t *arena = calloc(1, sizeof(hv_arena_t));
        arena->ctx = ctx;
        arena->offs = offs;
        arena->addr = curr;
        arena->is_main = (idx == 0);
        arena->index = idx;

        if (cb(arena, user) != 0) {
            free(arena);
            break;
        }

        free(arena);
        idx++;

        uint64_t next_addr;
        if (hv_read_mem(ctx, curr + offs->off_next, &next_addr, sizeof(next_addr)) != sizeof(next_addr))
            break;
        curr = next_addr;
    }
}

/* ============================================================================
 * Bin Access
 * ============================================================================/

struct hv_bin {
    hv_arena_t *arena;
    hv_glibc_bin_type_t type;
    size_t index;
    uint64_t addr;  // Address of bin head (fd/bk pair)
};

hv_bin_t *hv_glibc_get_bin(hv_arena_t *arena, hv_glibc_bin_type_t type, size_t idx) {
    glibc_offsets_t *offs = arena->offs;
    uint64_t bin_addr = 0;

    switch (type) {
        case HV_GLIBC_BIN_FAST:
            if (idx >= offs->nfastbins) return NULL;
            bin_addr = arena->addr + offs->off_fastbins + idx * 8;
            break;
        case HV_GLIBC_BIN_UNSORTED:
            if (idx != 0) return NULL;
            bin_addr = arena->addr + offs->off_bins;  // First bin is unsorted
            break;
        case HV_GLIBC_BIN_SMALL:
            if (idx >= 64) return NULL;  // Small bins 2-63
            bin_addr = arena->addr + offs->off_bins + (2 + idx) * 16;
            break;
        case HV_GLIBC_BIN_LARGE:
            if (idx >= 63) return NULL;  // Large bins 64-126
            bin_addr = arena->addr + offs->off_bins + (64 + idx) * 16;
            break;
        case HV_GLIBC_BIN_TCACHE:
            /* tcache is per-thread, not in arena */
            return NULL;
    }

    hv_bin_t *bin = calloc(1, sizeof(hv_bin_t));
    bin->arena = arena;
    bin->type = type;
    bin->index = idx;
    bin->addr = bin_addr;
    return bin;
}

/* ============================================================================
 * Chunk Structure
 * ============================================================================/

struct hv_chunk {
    hv_arena_t *arena;
    uint64_t addr;
    size_t size;
    int in_use;
    int is_mmap;
    int is_arena_chunk;  // Part of heap_info
};

uint64_t hv_chunk_addr(const hv_chunk_t *chunk) { return chunk->addr; }
size_t hv_chunk_size(const hv_chunk_t *chunk) { return chunk->size & ~0x7; }
int hv_chunk_is_free(const hv_chunk_t *chunk) { return !chunk->in_use; }
int hv_chunk_is_mmap(const hv_chunk_t *chunk) { return chunk->is_mmap; }
int hv_chunk_is_arena(const hv_chunk_t *chunk) { return chunk->is_arena_chunk; }

uint64_t hv_chunk_fd(const hv_chunk_t *chunk) {
    uint64_t fd = 0;
    hv_read_mem(chunk->arena->ctx, chunk->addr + chunk->arena->offs->off_fd, &fd, 8);
    return fd;
}

uint64_t hv_chunk_bk(const hv_chunk_t *chunk) {
    uint64_t bk = 0;
    hv_read_mem(chunk->arena->ctx, chunk->addr + chunk->arena->offs->off_bk, &bk, 8);
    return bk;
}

/* ============================================================================
 * Chunk Iteration
 * ============================================================================/

static int read_chunk(hv_context_t *ctx, glibc_offsets_t *offs, uint64_t addr, hv_chunk_t *out) {
    uint64_t size;
    if (hv_read_mem(ctx, addr + offs->off_size, &size, 8) != 8) return -1;
    out->size = size & ~0x7;
    out->in_use = (size & 0x1) != 0;
    out->is_mmap = (size & 0x2) != 0;
    out->is_arena_chunk = 0;
    out->addr = addr;
    return 0;
}

void hv_glibc_iterate_chunks(hv_arena_t *arena, hv_chunk_cb cb, void *user) {
    glibc_offsets_t *offs = arena->offs;
    hv_context_t *ctx = arena->ctx;

    /* Get heap_info for this arena */
    uint64_t heap_info_addr = 0;
    hv_read_mem(ctx, arena->addr + offs->off_ar_ptr, &heap_info_addr, 8);

    /* Follow heap_info chain */
    while (heap_info_addr != 0) {
        /* Read heap_info to get size and next pointer */
        uint64_t heap_size = 0;
        uint64_t next_heap = 0;
        hv_read_mem(ctx, heap_info_addr + offs->off_heap_size, &heap_size, 8);
        hv_read_mem(ctx, heap_info_addr + offs->off_prev, &next_heap, 8);

        /* First chunk is after heap_info struct */
        uint64_t chunk_addr = heap_info_addr + offs->heap_info_size;

        /* Iterate chunks in this heap until top chunk */
        uint64_t top_addr = 0;
        hv_read_mem(ctx, arena->addr + offs->off_top, &top_addr, 8);

        while (chunk_addr < heap_info_addr + heap_size && chunk_addr != top_addr) {
            hv_chunk_t chunk;
            chunk.arena = arena;
            if (read_chunk(ctx, offs, chunk_addr, &chunk) != 0) break;

            if (cb(&chunk, user) != 0) return;

            /* Next chunk */
            chunk_addr += hv_chunk_size(&chunk);
        }

        heap_info_addr = next_heap;
    }
}

void hv_glibc_iterate_bin(hv_bin_t *bin, hv_chunk_cb cb, void *user) {
    hv_arena_t *arena = bin->arena;
    glibc_offsets_t *offs = arena->offs;

    uint64_t fd = 0, bk = 0;
    hv_read_mem(arena->ctx, bin->addr, &fd, 8);
    hv_read_mem(arena->ctx, bin->addr + 8, &bk, 8);

    /* Traverse circular doubly linked list */
    uint64_t curr = fd;
    while (curr != bin->addr && curr != 0) {
        hv_chunk_t chunk;
        chunk.arena = arena;
        if (read_chunk(arena->ctx, offs, curr, &chunk) == 0) {
            if (cb(&chunk, user) != 0) break;
        }
        /* Next chunk via fd */
        uint64_t next = 0;
        hv_read_mem(arena->ctx, curr + offs->off_fd, &next, 8);
        curr = next;
    }
}

void hv_glibc_iterate_fastbin(hv_arena_t *arena, size_t idx, hv_chunk_cb cb, void *user) {
    glibc_offsets_t *offs = arena->offs;
    if (idx >= offs->nfastbins) return;

    uint64_t fastbin_addr = arena->addr + offs->off_fastbins + idx * 8;
    uint64_t curr = 0;
    hv_read_mem(arena->ctx, fastbin_addr, &curr, 8);

    while (curr != 0) {
        hv_chunk_t chunk;
        chunk.arena = arena;
        if (read_chunk(arena->ctx, offs, curr, &chunk) == 0) {
            if (cb(&chunk, user) != 0) break;
        }
        uint64_t next = 0;
        hv_read_mem(arena->ctx, curr + offs->off_fd, &next, 8);
        curr = next;
    }
}

void hv_glibc_iterate_tcache(hv_arena_t *arena, hv_chunk_cb cb, void *user) {
    /* tcache is in thread-local storage, not directly accessible from arena */
    /* Requires reading thread_arena pointer and tcache_perthread_struct */
    /* For now, iterate thread_local_storage symbol if available */
    hv_context_t *ctx = arena->ctx;
    uint64_t tcache_addr = hv_resolve_symbol(ctx, "tcache");
    if (!tcache_addr) return;

    glibc_offsets_t *offs = arena->offs;

    /* tcache_perthread_struct has counts[TCACHE_MAX_BINS] and entries[TCACHE_MAX_BINS] */
    /* Each entry is a singly-linked list via fd pointer */
    for (int i = 0; i < 64; i++) {  // TCACHE_MAX_BINS
        uint64_t count = 0;
        hv_read_mem(ctx, tcache_addr + 0x10 + i * 8, &count, 8);  // counts offset
        if (count == 0) continue;

        uint64_t entry = 0;
        hv_read_mem(ctx, tcache_addr + 0x10 + 64 * 8 + i * 8, &entry, 8);  // entries offset

        for (uint64_t j = 0; j < count && entry != 0; j++) {
            hv_chunk_t chunk = {
                .arena = arena,
                .addr = entry,
                .size = 0,
                .in_use = 0,
                .is_mmap = 0,
                .is_arena_chunk = 0,
            };

            /* Read size from chunk header */
            uint64_t size = 0;
            hv_read_mem(ctx, entry + offs->off_size, &size, 8);
            chunk.size = size & ~0x7;

            if (cb(&chunk, user) != 0) return;

            /* Next entry via fd */
            uint64_t next = 0;
            hv_read_mem(ctx, entry + offs->off_fd, &next, 8);
            entry = next;
        }
    }
}

hv_chunk_t *hv_glibc_top_chunk(hv_arena_t *arena) {
    glibc_offsets_t *offs = arena->offs;
    uint64_t top_addr = 0;
    hv_read_mem(arena->ctx, arena->addr + offs->off_top, &top_addr, 8);
    if (top_addr == 0) return NULL;

    hv_chunk_t *chunk = calloc(1, sizeof(hv_chunk_t));
    chunk->arena = arena;
    read_chunk(arena->ctx, offs, top_addr, chunk);
    return chunk;
}

void hv_glibc_iterate_mmap(hv_arena_t *arena, hv_chunk_cb cb, void *user) {
    /* mmap regions tracked separately in glibc - need to parse /proc/pid/maps
       or follow next pointers from main_arena */
    (void)arena; (void)cb; (void)user;
}