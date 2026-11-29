#include "../../include/heapviz.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * JSON Output
 * ============================================================================*/

static void json_indent(FILE *out, int level, int pretty) {
    if (!pretty) return;
    for (int i = 0; i < level; i++) fprintf(out, "  ");
}

static void json_newline(FILE *out, int pretty) {
    if (pretty) fprintf(out, "\n");
}

static void print_chunk_json(FILE *out, hv_chunk_t *chunk, const hv_output_opts_t *opts, int level) {
    json_indent(out, level, opts->pretty);
    fprintf(out, "{\"addr\":\"0x%lx\",\"size\":%zu,\"free\":%s,\"mmap\":%s,\"arena_chunk\":%s",
            hv_chunk_addr(chunk), hv_chunk_size(chunk),
            hv_chunk_is_free(chunk) ? "true" : "false",
            hv_chunk_is_mmap(chunk) ? "true" : "false",
            hv_chunk_is_arena(chunk) ? "true" : "false");

    if (opts->include_metadata) {
        fprintf(out, ",\"fd\":\"0x%lx\",\"bk\":\"0x%lx\"",
                hv_chunk_fd(chunk), hv_chunk_bk(chunk));
    }

    if (opts->include_data && hv_chunk_size(chunk) > 0) {
        size_t limit = opts->data_limit ? opts->data_limit : hv_chunk_size(chunk);
        limit = limit < hv_chunk_size(chunk) ? limit : hv_chunk_size(chunk);
        uint8_t *data = malloc(limit);
        if (data && hv_read_mem(chunk->arena->ctx, hv_chunk_addr(chunk), data, limit) == (ssize_t)limit) {
            fprintf(out, ",\"data\":\"");
            for (size_t i = 0; i < limit; i++) fprintf(out, "%02x", data[i]);
            fprintf(out, "\"");
        }
        free(data);
    }

    fprintf(out, "}");
}

static void print_bin_json(FILE *out, hv_bin_t *bin, const hv_output_opts_t *opts, int level) {
    json_indent(out, level, opts->pretty);
    fprintf(out, "{\"type\":%d,\"index\":%zu,\"addr\":\"0x%lx\",\"chunks\":[",
            bin->type, bin->index, bin->addr);

    int first = 1;
    hv_glibc_iterate_bin(bin, [](hv_chunk_t *chunk, void *user) {
        FILE *out = ((void**)user)[0];
        const hv_output_opts_t *opts = ((void**)user)[1];
        int *first = ((void**)user)[2];
        int level = (int)((uintptr_t)((void**)user)[3]);

        if (!*first) fprintf(out, ",");
        *first = 0;
        json_newline(out, opts->pretty);
        print_chunk_json(out, chunk, opts, level + 1);
        return 0;
    }, (void*[]){out, opts, &first, (void*)(uintptr_t)(level + 1)});

    json_newline(out, opts->pretty);
    json_indent(out, level, opts->pretty);
    fprintf(out, "]}");
}

static void print_arena_json(FILE *out, hv_arena_t *arena, const hv_output_opts_t *opts, int level) {
    json_indent(out, level, opts->pretty);
    fprintf(out, "{\"addr\":\"0x%lx\",\"index\":%d,\"is_main\":%s,\"bins\":[",
            arena->addr, arena->index, arena->is_main ? "true" : "false");

    int first = 1;

    /* Fastbins */
    for (int i = 0; i < 10; i++) {
        hv_bin_t *bin = hv_glibc_get_bin(arena, HV_GLIBC_BIN_FAST, i);
        if (bin) {
            if (!first) fprintf(out, ",");
            first = 0;
            json_newline(out, opts->pretty);
            print_bin_json(out, bin, opts, level + 1);
            free(bin);
        }
    }

    /* Unsorted bin */
    hv_bin_t *unsorted = hv_glibc_get_bin(arena, HV_GLIBC_BIN_UNSORTED, 0);
    if (unsorted) {
        if (!first) fprintf(out, ",");
        first = 0;
        json_newline(out, opts->pretty);
        print_bin_json(out, unsorted, opts, level + 1);
        free(unsorted);
    }

    /* Small bins */
    for (int i = 0; i < 62; i++) {
        hv_bin_t *bin = hv_glibc_get_bin(arena, HV_GLIBC_BIN_SMALL, i);
        if (bin) {
            if (!first) fprintf(out, ",");
            first = 0;
            json_newline(out, opts->pretty);
            print_bin_json(out, bin, opts, level + 1);
            free(bin);
        }
    }

    /* Large bins */
    for (int i = 0; i < 63; i++) {
        hv_bin_t *bin = hv_glibc_get_bin(arena, HV_GLIBC_BIN_LARGE, i);
        if (bin) {
            if (!first) fprintf(out, ",");
            first = 0;
            json_newline(out, opts->pretty);
            print_bin_json(out, bin, opts, level + 1);
            free(bin);
        }
    }

    json_newline(out, opts->pretty);
    json_indent(out, level, opts->pretty);
    fprintf(out, "]}");
}

static void print_jemalloc_arena_json(FILE *out, hv_arena_t *arena, const hv_output_opts_t *opts, int level) {
    json_indent(out, level, opts->pretty);
    fprintf(out, "{\"addr\":\"0x%lx\",\"index\":%zu}",
            hv_jemalloc_arena_addr(arena), arena->index);
}

static void print_slab_cache_json(FILE *out, hv_cache_t *cache, const hv_output_opts_t *opts, int level) {
    json_indent(out, level, opts->pretty);
    fprintf(out, "{\"name\":\"%s\",\"addr\":\"0x%lx\",\"object_size\":%zu",
            hv_cache_name(cache), hv_cache_addr(cache), hv_cache_object_size(cache));
    if (opts->include_metadata) {
        fprintf(out, ",\"slab_order\":%zu,\"flags\":%u", hv_cache_slab_order(cache), hv_cache_flags(cache));
    }
    fprintf(out, "}");
}

int hv_dump_arena_json(hv_arena_t *arena, const hv_output_opts_t *opts) {
    if (!arena || !opts || !opts->out) return -1;
    FILE *out = opts->out;

    if (opts->format == HV_FMT_JSON) {
        if (arena->ctx->allocator == HV_ALLOC_JEMALLOC) {
            print_jemalloc_arena_json(out, arena, opts, 0);
        } else {
            print_arena_json(out, arena, opts, 0);
        }
        json_newline(out, opts->pretty);
    } else if (opts->format == HV_FMT_SUMMARY) {
        fprintf(out, "Arena 0x%lx (index %d, %s)\n", arena->addr, arena->index,
                arena->is_main ? "main" : "thread");
    }
    return 0;
}

int hv_dump_cache_json(hv_cache_t *cache, const hv_output_opts_t *opts) {
    if (!cache || !opts || !opts->out) return -1;
    FILE *out = opts->out;

    if (opts->format == HV_FMT_JSON) {
        print_slab_cache_json(out, cache, opts, 0);
        json_newline(out, opts->pretty);
    } else if (opts->format == HV_FMT_SUMMARY) {
        fprintf(out, "Cache %s (addr 0x%lx, obj_size %zu)\n",
                hv_cache_name(cache), hv_cache_addr(cache), hv_cache_object_size(cache));
    }
    return 0;
}

int hv_dump_stats_json(hv_stats_t *stats, const hv_output_opts_t *opts) {
    if (!stats || !opts || !opts->out) return -1;
    FILE *out = opts->out;

    if (opts->format == HV_FMT_JSON) {
        fprintf(out, "{");
        fprintf(out, "\"total_arenas\":%zu,", stats->total_arenas);
        fprintf(out, "\"total_chunks\":%zu,", stats->total_chunks);
        fprintf(out, "\"free_chunks\":%zu,", stats->free_chunks);
        fprintf(out, "\"total_bytes\":%zu,", stats->total_bytes);
        fprintf(out, "\"free_bytes\":%zu,", stats->free_bytes);
        fprintf(out, "\"largest_free\":%zu,", stats->largest_free);
        fprintf(out, "\"mmap_regions\":%zu,", stats->mmap_regions);
        fprintf(out, "\"mmap_bytes\":%zu", stats->mmap_bytes);
        fprintf(out, "}");
        json_newline(out, opts->pretty);
    } else if (opts->format == HV_FMT_SUMMARY) {
        fprintf(out, "=== Heap Statistics ===\n");
        fprintf(out, "Total arenas:    %zu\n", stats->total_arenas);
        fprintf(out, "Total chunks:    %zu\n", stats->total_chunks);
        fprintf(out, "Free chunks:     %zu\n", stats->free_chunks);
        fprintf(out, "Total bytes:     %zu (%.2f MB)\n", stats->total_bytes, stats->total_bytes / 1024.0 / 1024.0);
        fprintf(out, "Free bytes:      %zu (%.2f MB)\n", stats->free_bytes, stats->free_bytes / 1024.0 / 1024.0);
        fprintf(out, "Largest free:    %zu (%.2f KB)\n", stats->largest_free, stats->largest_free / 1024.0);
        fprintf(out, "Mmap regions:    %zu\n", stats->mmap_regions);
        fprintf(out, "Mmap bytes:      %zu (%.2f MB)\n", stats->mmap_bytes, stats->mmap_bytes / 1024.0 / 1024.0);
    }
    return 0;
}

const hv_output_opts_t hv_default_output_opts = {
    .format = HV_FMT_SUMMARY,
    .out = NULL,
    .pretty = 0,
    .include_metadata = 1,
    .include_data = 0,
    .data_limit = 0,
};