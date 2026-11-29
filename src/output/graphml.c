#include "../../include/heapviz.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * GraphML Output - for visualization in yEd, Gephi, Cytoscape, etc.
 * ============================================================================*/

static int node_id = 0;

static const char *allocator_to_color(hv_allocator_t alloc) {
    switch (alloc) {
        case HV_ALLOC_GLIBC: return "#4CAF50";
        case HV_ALLOC_JEMALLOC: return "#2196F3";
        case HV_ALLOC_SLAB: return "#FF9800";
        default: return "#9E9E9E";
    }
}

static void print_chunk_graphml(FILE *out, hv_chunk_t *chunk, const hv_output_opts_t *opts) {
    int id = node_id++;
    const char *color = hv_chunk_is_free(chunk) ? "#8BC34A" : "#F44336";
    if (hv_chunk_is_mmap(chunk)) color = "#9C27B0";

    fprintf(out, "  <node id=\"n%d\">\n", id);
    fprintf(out, "    <data key=\"label\">Chunk 0x%lx</data>\n", hv_chunk_addr(chunk));
    fprintf(out, "    <data key=\"addr\">0x%lx</data>\n", hv_chunk_addr(chunk));
    fprintf(out, "    <data key=\"size\">%zu</data>\n", hv_chunk_size(chunk));
    fprintf(out, "    <data key=\"free\">%s</data>\n", hv_chunk_is_free(chunk) ? "true" : "false");
    fprintf(out, "    <data key=\"mmap\">%s</data>\n", hv_chunk_is_mmap(chunk) ? "true" : "false");
    fprintf(out, "    <data key=\"color\">%s</data>\n", color);
    fprintf(out, "  </node>\n");

    /* Edge to fd if free */
    if (hv_chunk_is_free(chunk)) {
        uint64_t fd = hv_chunk_fd(chunk);
        if (fd != 0) {
            fprintf(out, "  <edge id=\"e%d\" source=\"n%d\" target=\"n%lu\"/>\n",
                    node_id++, id, (unsigned long)fd);
        }
    }
}

static void print_arena_graphml(FILE *out, hv_arena_t *arena, const hv_output_opts_t *opts) {
    int arena_id = node_id++;
    fprintf(out, "  <node id=\"n%d\">\n", arena_id);
    fprintf(out, "    <data key=\"label\">Arena 0x%lx (%s)</data>\n", arena->addr, arena->is_main ? "main" : "thread");
    fprintf(out, "    <data key=\"addr\">0x%lx</data>\n", arena->addr);
    fprintf(out, "    <data key=\"type\">arena</data>\n");
    fprintf(out, "    <data key=\"color\">%s</data>\n", allocator_to_color(arena->ctx->allocator));
    fprintf(out, "  </node>\n");

    /* Fastbins */
    for (int i = 0; i < 10; i++) {
        hv_bin_t *bin = hv_glibc_get_bin(arena, HV_GLIBC_BIN_FAST, i);
        if (bin) {
            int bin_id = node_id++;
            fprintf(out, "  <node id=\"n%d\">\n", bin_id);
            fprintf(out, "    <data key=\"label\">Fastbin[%d]</data>\n", i);
            fprintf(out, "    <data key=\"type\">fastbin</data>\n");
            fprintf(out, "  </node>\n");
            fprintf(out, "  <edge id=\"e%d\" source=\"n%d\" target=\"n%d\"/>\n", node_id++, arena_id, bin_id);

            hv_glibc_iterate_fastbin(arena, i, [](hv_chunk_t *chunk, void *user) {
                FILE *out = user;
                print_chunk_graphml(out, chunk, NULL);
                return 0;
            }, out);

            free(bin);
        }
    }

    /* Unsorted bin */
    hv_bin_t *unsorted = hv_glibc_get_bin(arena, HV_GLIBC_BIN_UNSORTED, 0);
    if (unsorted) {
        int bin_id = node_id++;
        fprintf(out, "  <node id=\"n%d\">\n", bin_id);
        fprintf(out, "    <data key=\"label\">Unsorted Bin</data>\n");
        fprintf(out, "    <data key=\"type\">unsorted</data>\n");
        fprintf(out, "  </node>\n");
        fprintf(out, "  <edge id=\"e%d\" source=\"n%d\" target=\"n%d\"/>\n", node_id++, arena_id, bin_id);

        hv_glibc_iterate_bin(unsorted, [](hv_chunk_t *chunk, void *user) {
            FILE *out = user;
            print_chunk_graphml(out, chunk, NULL);
            return 0;
        }, out);

        free(unsorted);
    }

    /* Small/Large bins - similar */
    for (int i = 0; i < 62; i++) {
        hv_bin_t *bin = hv_glibc_get_bin(arena, HV_GLIBC_BIN_SMALL, i);
        if (bin) {
            int bin_id = node_id++;
            fprintf(out, "  <node id=\"n%d\">\n", bin_id);
            fprintf(out, "    <data key=\"label\">Smallbin[%d]</data>\n", i);
            fprintf(out, "    <data key=\"type\">smallbin</data>\n");
            fprintf(out, "  </node>\n");
            fprintf(out, "  <edge id=\"e%d\" source=\"n%d\" target=\"n%d\"/>\n", node_id++, arena_id, bin_id);

            hv_glibc_iterate_bin(bin, [](hv_chunk_t *chunk, void *user) {
                FILE *out = user;
                print_chunk_graphml(out, chunk, NULL);
                return 0;
            }, out);
            free(bin);
        }
    }

    for (int i = 0; i < 63; i++) {
        hv_bin_t *bin = hv_glibc_get_bin(arena, HV_GLIBC_BIN_LARGE, i);
        if (bin) {
            int bin_id = node_id++;
            fprintf(out, "  <node id=\"n%d\">\n", bin_id);
            fprintf(out, "    <data key=\"label\">Largebin[%d]</data>\n", i);
            fprintf(out, "    <data key=\"type\">largebin</data>\n");
            fprintf(out, "  </node>\n");
            fprintf(out, "  <edge id=\"e%d\" source=\"n%d\" target=\"n%d\"/>\n", node_id++, arena_id, bin_id);

            hv_glibc_iterate_bin(bin, [](hv_chunk_t *chunk, void *user) {
                FILE *out = user;
                print_chunk_graphml(out, chunk, NULL);
                return 0;
            }, out);
            free(bin);
        }
    }
}

static void print_slab_cache_graphml(FILE *out, hv_cache_t *cache, const hv_output_opts_t *opts) {
    int cache_id = node_id++;
    fprintf(out, "  <node id=\"n%d\">\n", cache_id);
    fprintf(out, "    <data key=\"label\">Cache %s</data>\n", hv_cache_name(cache));
    fprintf(out, "    <data key=\"addr\">0x%lx</data>\n", hv_cache_addr(cache));
    fprintf(out, "    <data key=\"object_size\">%zu</data>\n", hv_cache_object_size(cache));
    fprintf(out, "    <data key=\"type\">slab_cache</data>\n");
    fprintf(out, "    <data key=\"color\">%s</data>\n", allocator_to_color(HV_ALLOC_SLAB));
    fprintf(out, "  </node>\n");

    hv_cache_iterate_slabs(cache, [](hv_slab_t *slab, void *user) {
        FILE *out = user;
        int slab_id = node_id++;
        fprintf(out, "  <node id=\"n%d\">\n", slab_id);
        fprintf(out, "    <data key=\"label\">Slab 0x%lx</data>\n", hv_slab_addr(slab));
        fprintf(out, "    <data key=\"inuse\">%zu</data>\n", hv_slab_inuse(slab));
        fprintf(out, "    <data key=\"objects\">%zu</data>\n", hv_slab_objects(slab));
        fprintf(out, "    <data key=\"type\">slab</data>\n");
        fprintf(out, "  </node>\n");
        fprintf(out, "  <edge id=\"e%d\" source=\"n%d\" target=\"n%d\"/>\n", node_id++, (int)(uintptr_t)user, slab_id);

        hv_slab_iterate_objects(slab, [](hv_object_t *obj, void *user) {
            FILE *out = user;
            int obj_id = node_id++;
            fprintf(out, "  <node id=\"n%d\">\n", obj_id);
            fprintf(out, "    <data key=\"label\">Obj 0x%lx</data>\n", hv_object_addr(obj));
            fprintf(out, "    <data key=\"free\">%s</data>\n", hv_object_is_free(obj) ? "true" : "false");
            fprintf(out, "    <data key=\"type\">object</data>\n");
            fprintf(out, "  </node>\n");
            fprintf(out, "  <edge id=\"e%d\" source=\"n%d\" target=\"n%d\"/>\n", node_id++, (int)(uintptr_t)user - 1, obj_id);
            return 0;
        }, (void*)(uintptr_t)slab_id);
        return 0;
    }, (void*)(uintptr_t)cache_id);
}

int hv_dump_arena_graphml(hv_arena_t *arena, const hv_output_opts_t *opts) {
    if (!arena || !opts || !opts->out) return -1;
    FILE *out = opts->out;

    if (opts->format == HV_FMT_GRAPHML) {
        if (arena->ctx->allocator == HV_ALLOC_SLAB) {
            /* Should not be called for slab */
        } else if (arena->ctx->allocator == HV_ALLOC_JEMALLOC) {
            int arena_id = node_id++;
            fprintf(out, "  <node id=\"n%d\">\n", arena_id);
            fprintf(out, "    <data key=\"label\">Jemalloc Arena %zu</data>\n", arena->index);
            fprintf(out, "    <data key=\"addr\">0x%lx</data>\n", hv_jemalloc_arena_addr(arena));
            fprintf(out, "    <data key=\"type\">jemalloc_arena</data>\n");
            fprintf(out, "    <data key=\"color\">%s</data>\n", allocator_to_color(HV_ALLOC_JEMALLOC));
            fprintf(out, "  </node>\n");
        } else {
            print_arena_graphml(out, arena, opts);
        }
    }
    return 0;
}

int hv_dump_cache_graphml(hv_cache_t *cache, const hv_output_opts_t *opts) {
    if (!cache || !opts || !opts->out) return -1;
    FILE *out = opts->out;

    if (opts->format == HV_FMT_GRAPHML) {
        print_slab_cache_graphml(out, cache, opts);
    }
    return 0;
}

int hv_dump_stats_graphml(hv_stats_t *stats, const hv_output_opts_t *opts) {
    (void)stats; (void)opts;
    return 0;  /* Stats not typically shown in GraphML */
}

/* GraphML document wrapper - call before/after dumping */
void hv_graphml_begin(FILE *out, const char *title) {
    fprintf(out, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    fprintf(out, "<graphml xmlns=\"http://graphml.graphdrawing.org/xmlns\"\n");
    fprintf(out, "         xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\"\n");
    fprintf(out, "         xsi:schemaLocation=\"http://graphml.graphdrawing.org/xmlns\n");
    fprintf(out, "         http://graphml.graphdrawing.org/xmlns/1.0/graphml.xsd\">\n");
    fprintf(out, "  <key id=\"label\" for=\"all\" attr.name=\"label\" attr.type=\"string\"/>\n");
    fprintf(out, "  <key id=\"addr\" for=\"node\" attr.name=\"addr\" attr.type=\"string\"/>\n");
    fprintf(out, "  <key id=\"size\" for=\"node\" attr.name=\"size\" attr.type=\"long\"/>\n");
    fprintf(out, "  <key id=\"free\" for=\"node\" attr.name=\"free\" attr.type=\"boolean\"/>\n");
    fprintf(out, "  <key id=\"mmap\" for=\"node\" attr.name=\"mmap\" attr.type=\"boolean\"/>\n");
    fprintf(out, "  <key id=\"color\" for=\"node\" attr.name=\"color\" attr.type=\"string\"/>\n");
    fprintf(out, "  <key id=\"type\" for=\"node\" attr.name=\"type\" attr.type=\"string\"/>\n");
    fprintf(out, "  <key id=\"inuse\" for=\"node\" attr.name=\"inuse\" attr.type=\"long\"/>\n");
    fprintf(out, "  <key id=\"objects\" for=\"node\" attr.name=\"objects\" attr.type=\"long\"/>\n");
    fprintf(out, "  <key id=\"object_size\" for=\"node\" attr.name=\"object_size\" attr.type=\"long\"/>\n");
    fprintf(out, "  <graph id=\"G\" edgedefault=\"directed\">\n");
    if (title) fprintf(out, "    <data key=\"label\">%s</data>\n", title);
}

void hv_graphml_end(FILE *out) {
    fprintf(out, "  </graph>\n");
    fprintf(out, "</graphml>\n");
}