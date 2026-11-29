#include "../../include/heapviz.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Human-Readable Summary Output
 * ============================================================================*/

static void print_chunk_summary(FILE *out, hv_chunk_t *chunk, int indent) {
    for (int i = 0; i < indent; i++) fprintf(out, "  ");
    fprintf(out, "Chunk 0x%lx: size=%zu ", hv_chunk_addr(chunk), hv_chunk_size(chunk));
    if (hv_chunk_is_free(chunk)) fprintf(out, "[FREE] ");
    if (hv_chunk_is_mmap(chunk)) fprintf(out, "[MMAP] ");
    if (hv_chunk_is_arena(chunk)) fprintf(out, "[ARENA] ");
    fprintf(out, "fd=0x%lx bk=0x%lx\n", hv_chunk_fd(chunk), hv_chunk_bk(chunk));
}

static void print_bin_summary(FILE *out, hv_bin_t *bin, int indent) {
    for (int i = 0; i < indent; i++) fprintf(out, "  ");
    const char *type_name[] = {"Fastbin", "Unsorted", "Smallbin", "Largebin", "Tcache"};
    fprintf(out, "%s[%zu] @ 0x%lx:\n", type_name[bin->type], bin->index, bin->addr);

    hv_glibc_iterate_bin(bin, [](hv_chunk_t *chunk, void *user) {
        FILE *out = user;
        print_chunk_summary(out, chunk, 2);
        return 0;
    }, out);
}

int hv_dump_arena_summary(hv_arena_t *arena, const hv_output_opts_t *opts) {
    if (!arena || !opts || !opts->out) return -1;
    FILE *out = opts->out;

    if (opts->format == HV_FMT_SUMMARY) {
        fprintf(out, "\n=== Arena %d (0x%lx) %s ===\n",
                arena->index, arena->addr, arena->is_main ? "(main)" : "(thread)");

        /* Fastbins */
        fprintf(out, "\n  Fastbins:\n");
        for (int i = 0; i < 10; i++) {
            hv_bin_t *bin = hv_glibc_get_bin(arena, HV_GLIBC_BIN_FAST, i);
            if (bin) {
                size_t count = 0;
                hv_glibc_iterate_fastbin(arena, i, [](hv_chunk_t *c, void *u) {
                    (*(size_t*)u)++;
                    return 0;
                }, &count);
                if (count > 0) {
                    fprintf(out, "    [%d] (0x%zx bytes): %zu chunks\n", i, (size_t)(32 + i * 8), count);
                }
                free(bin);
            }
        }

        /* Unsorted bin */
        hv_bin_t *unsorted = hv_glibc_get_bin(arena, HV_GLIBC_BIN_UNSORTED, 0);
        if (unsorted) {
            size_t count = 0;
            hv_glibc_iterate_bin(unsorted, [](hv_chunk_t *c, void *u) { (*(size_t*)u)++; return 0; }, &count);
            fprintf(out, "\n  Unsorted bin: %zu chunks\n", count);
            if (opts->include_metadata && count > 0) {
                hv_glibc_iterate_bin(unsorted, [](hv_chunk_t *c, void *u) {
                    print_chunk_summary((FILE*)u, c, 2);
                    return 0;
                }, out);
            }
            free(unsorted);
        }

        /* Small bins */
        fprintf(out, "\n  Small bins:\n");
        for (int i = 0; i < 62; i++) {
            hv_bin_t *bin = hv_glibc_get_bin(arena, HV_GLIBC_BIN_SMALL, i);
            if (bin) {
                size_t count = 0;
                hv_glibc_iterate_bin(bin, [](hv_chunk_t *c, void *u) { (*(size_t*)u)++; return 0; }, &count);
                if (count > 0) {
                    fprintf(out, "    [%d] (0x%zx bytes): %zu chunks\n", i + 2, (size_t)((i + 2) * 8), count);
                }
                free(bin);
            }
        }

        /* Large bins */
        fprintf(out, "\n  Large bins:\n");
        for (int i = 0; i < 63; i++) {
            hv_bin_t *bin = hv_glibc_get_bin(arena, HV_GLIBC_BIN_LARGE, i);
            if (bin) {
                size_t count = 0;
                hv_glibc_iterate_bin(bin, [](hv_chunk_t *c, void *u) { (*(size_t*)u)++; return 0; }, &count);
                if (count > 0) {
                    size_t min_size = (i < 32) ? 512 + i * 64 : 1024 + (i - 32) * 512;
                    fprintf(out, "    [%d] (>=%zu bytes): %zu chunks\n", i, min_size, count);
                }
                free(bin);
            }
        }

        /* Top chunk */
        hv_chunk_t *top = hv_glibc_top_chunk(arena);
        if (top) {
            fprintf(out, "\n  Top chunk: 0x%lx (%zu bytes, %s)\n",
                    hv_chunk_addr(top), hv_chunk_size(top),
                    hv_chunk_is_free(top) ? "free" : "in use");
            free(top);
        }
    }
    return 0;
}

int hv_dump_cache_summary(hv_cache_t *cache, const hv_output_opts_t *opts) {
    if (!cache || !opts || !opts->out) return -1;
    FILE *out = opts->out;

    if (opts->format == HV_FMT_SUMMARY) {
        fprintf(out, "\n=== Slab Cache: %s ===\n", hv_cache_name(cache));
        fprintf(out, "  Address:      0x%lx\n", hv_cache_addr(cache));
        fprintf(out, "  Object size:  %zu bytes\n", hv_cache_object_size(cache));
        fprintf(out, "  Slab order:   %zu\n", hv_cache_slab_order(cache));
        fprintf(out, "  Flags:        0x%x\n", hv_cache_flags(cache));

        size_t total_slabs = 0, partial = 0, full = 0, free = 0;
        size_t total_objs = 0, used_objs = 0;

        hv_cache_iterate_slabs(cache, [](hv_slab_t *slab, void *user) {
            size_t *counters = user;
            counters[0]++;  // total_slabs
            if (hv_slab_is_partial(slab)) counters[1]++;
            else if (hv_slab_is_full(slab)) counters[2]++;
            else counters[3]++;
            counters[4] += hv_slab_objects(slab);
            counters[5] += hv_slab_inuse(slab);
            return 0;
        }, (size_t[6]){0});

        size_t *counters = (size_t[6]){0};
        hv_cache_iterate_slabs(cache, [](hv_slab_t *slab, void *user) {
            size_t *c = user;
            c[0]++;
            if (hv_slab_is_partial(slab)) c[1]++;
            else if (hv_slab_is_full(slab)) c[2]++;
            else c[3]++;
            c[4] += hv_slab_objects(slab);
            c[5] += hv_slab_inuse(slab);
            return 0;
        }, counters);

        fprintf(out, "  Slabs:        total=%zu partial=%zu full=%zu free=%zu\n",
                counters[0], counters[1], counters[2], counters[3]);
        fprintf(out, "  Objects:      total=%zu used=%zu free=%zu\n",
                counters[4], counters[5], counters[4] - counters[5]);
    }
}

int hv_dump_stats_summary(hv_stats_t *stats, const hv_output_opts_t *opts) {
    if (!stats || !opts || !opts->out) return -1;
    FILE *out = opts->out;

    if (opts->format == HV_FMT_SUMMARY) {
        fprintf(out, "\n=== Heap Statistics ===\n");
        fprintf(out, "  Total arenas:       %zu\n", stats->total_arenas);
        fprintf(out, "  Total chunks:       %zu\n", stats->total_chunks);
        fprintf(out, "  Free chunks:        %zu\n", stats->free_chunks);
        fprintf(out, "  Total bytes:        %zu (%.2f MB)\n", stats->total_bytes, stats->total_bytes / 1024.0 / 1024.0);
        fprintf(out, "  Free bytes:         %zu (%.2f MB)\n", stats->free_bytes, stats->free_bytes / 1024.0 / 1024.0);
        fprintf(out, "  Largest free chunk: %zu (%.2f KB)\n", stats->largest_free, stats->largest_free / 1024.0);
        fprintf(out, "  Mmap regions:       %zu\n", stats->mmap_regions);
        fprintf(out, "  Mmap bytes:         %zu (%.2f MB)\n", stats->mmap_bytes, stats->mmap_bytes / 1024.0 / 1024.0);

        if (stats->total_arenas > 0) {
            fprintf(out, "\n  Fastbin counts:\n");
            for (int i = 0; i < 10; i++) {
                if (stats->fastbin_counts[i] > 0) {
                    fprintf(out, "    [%d] (0x%zx): %zu\n", i, (size_t)(32 + i * 8), stats->fastbin_counts[i]);
                }
            }
        }
    }
    return 0;
}