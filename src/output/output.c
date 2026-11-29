#include "../../include/heapviz.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Output Dispatcher - routes to format-specific implementations
 * ============================================================================*/

/* Forward declarations for format-specific implementations */
extern int hv_dump_arena_json(hv_arena_t *arena, const hv_output_opts_t *opts);
extern int hv_dump_cache_json(hv_cache_t *cache, const hv_output_opts_t *opts);
extern int hv_dump_stats_json(hv_stats_t *stats, const hv_output_opts_t *opts);

extern int hv_dump_arena_graphml(hv_arena_t *arena, const hv_output_opts_t *opts);
extern int hv_dump_cache_graphml(hv_cache_t *cache, const hv_output_opts_t *opts);
extern int hv_dump_stats_graphml(hv_stats_t *stats, const hv_output_opts_t *opts);

extern int hv_dump_arena_summary(hv_arena_t *arena, const hv_output_opts_t *opts);
extern int hv_dump_cache_summary(hv_cache_t *cache, const hv_output_opts_t *opts);
extern int hv_dump_stats_summary(hv_stats_t *stats, const hv_output_opts_t *opts);

int hv_dump_arena(hv_arena_t *arena, const hv_output_opts_t *opts) {
    if (!arena || !opts || !opts->out) return -1;

    switch (opts->format) {
        case HV_FMT_JSON:
            return hv_dump_arena_json(arena, opts);
        case HV_FMT_GRAPHML:
            return hv_dump_arena_graphml(arena, opts);
        case HV_FMT_SUMMARY:
            return hv_dump_arena_summary(arena, opts);
        default:
            return -1;
    }
}

int hv_dump_cache(hv_cache_t *cache, const hv_output_opts_t *opts) {
    if (!cache || !opts || !opts->out) return -1;

    switch (opts->format) {
        case HV_FMT_JSON:
            return hv_dump_cache_json(cache, opts);
        case HV_FMT_GRAPHML:
            return hv_dump_cache_graphml(cache, opts);
        case HV_FMT_SUMMARY:
            return hv_dump_cache_summary(cache, opts);
        default:
            return -1;
    }
}

int hv_dump_stats(hv_stats_t *stats, const hv_output_opts_t *opts) {
    if (!stats || !opts || !opts->out) return -1;

    switch (opts->format) {
        case HV_FMT_JSON:
            return hv_dump_stats_json(stats, opts);
        case HV_FMT_GRAPHML:
            return hv_dump_stats_graphml(stats, opts);
        case HV_FMT_SUMMARY:
            return hv_dump_stats_summary(stats, opts);
        default:
            return -1;
    }
}

const hv_output_opts_t hv_default_output_opts = {
    .format = HV_FMT_SUMMARY,
    .out = NULL,
    .pretty = 0,
    .include_metadata = 1,
    .include_data = 0,
    .data_limit = 0,
};