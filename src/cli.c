#include "../include/heapviz.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <getopt.h>

static void print_usage(const char *prog) {
    fprintf(stderr, "Usage: %s [options]\n", prog);
    fprintf(stderr, "\nOptions:\n");
    fprintf(stderr, "  -p, --pid PID          Attach to live process (requires ptrace)\n");
    fprintf(stderr, "  -c, --core FILE        Analyze ELF coredump\n");
    fprintf(stderr, "  -k, --vmcore FILE      Analyze kernel vmcore (kdump)\n");
    fprintf(stderr, "  -v, --vmlinux FILE     vmlinux path (for vmcore)\n");
    fprintf(stderr, "  -a, --allocator TYPE   Allocator: glibc, jemalloc, slab (default: glibc)\n");
    fprintf(stderr, "  -f, --format FMT       Output format: json, graphml, summary, raw (default: summary)\n");
    fprintf(stderr, "  -o, --output FILE      Output file (default: stdout)\n");
    fprintf(stderr, "  -j, --json             Shortcut for --format json\n");
    fprintf(stderr, "  -g, --graphml          Shortcut for --format graphml\n");
    fprintf(stderr, "  -s, --summary          Shortcut for --format summary\n");
    fprintf(stderr, "  -C, --cache NAME       Slab cache name to dump (for slab allocator)\n");
    fprintf(stderr, "  -A, --arena INDEX      Arena index to dump (for glibc/jemalloc)\n");
    fprintf(stderr, "  -B, --bin TYPE,IDX     Bin to dump (e.g., fast,0 unsorted,0 small,1 large,2)\n");
    fprintf(stderr, "  --pretty               Pretty print JSON/GraphML\n");
    fprintf(stderr, "  --include-data         Include chunk/user data in output\n");
    fprintf(stderr, "  --data-limit N         Max bytes per chunk (0 = unlimited)\n");
    fprintf(stderr, "  -h, --help             Show this help\n");
    fprintf(stderr, "  --version              Show version\n");
}

static void print_version(void) {
    printf("heapviz %s (API %d)\n", hv_version(), hv_api_version());
}

int main(int argc, char **argv) {
    static struct option long_opts[] = {
        {"pid",        required_argument, 0, 'p'},
        {"core",       required_argument, 0, 'c'},
        {"vmcore",     required_argument, 0, 'k'},
        {"vmlinux",    required_argument, 0, 'v'},
        {"allocator",  required_argument, 0, 'a'},
        {"format",     required_argument, 0, 'f'},
        {"output",     required_argument, 0, 'o'},
        {"json",       no_argument,       0, 'j'},
        {"graphml",    no_argument,       0, 'g'},
        {"summary",    no_argument,       0, 's'},
        {"cache",      required_argument, 0, 'C'},
        {"arena",      required_argument, 0, 'A'},
        {"bin",        required_argument, 0, 'B'},
        {"pretty",     no_argument,       0, 1000},
        {"include-data", no_argument,     0, 1001},
        {"data-limit", required_argument, 0, 1002},
        {"help",       no_argument,       0, 'h'},
        {"version",    no_argument,       0, 1003},
        {0, 0, 0, 0}
    };

    hv_allocator_t allocator = HV_ALLOC_GLIBC;
    hv_format_t format = HV_FMT_SUMMARY;
    const char *output_file = NULL;
    const char *pid_str = NULL;
    const char *core_file = NULL;
    const char *vmcore_file = NULL;
    const char *vmlinux_file = NULL;
    const char *cache_name = NULL;
    size_t arena_index = 0;
    hv_glibc_bin_type_t bin_type = HV_GLIBC_BIN_UNSORTED;
    size_t bin_index = 0;
    int pretty = 0;
    int include_data = 0;
    size_t data_limit = 0;

    int opt;
    while ((opt = getopt_long(argc, argv, "p:c:k:v:a:f:o:jgsC:A:B:h", long_opts, NULL)) != -1) {
        switch (opt) {
            case 'p': pid_str = optarg; break;
            case 'c': core_file = optarg; break;
            case 'k': vmcore_file = optarg; break;
            case 'v': vmlinux_file = optarg; break;
            case 'a':
                if (strcmp(optarg, "glibc") == 0) allocator = HV_ALLOC_GLIBC;
                else if (strcmp(optarg, "jemalloc") == 0) allocator = HV_ALLOC_JEMALLOC;
                else if (strcmp(optarg, "slab") == 0) allocator = HV_ALLOC_SLAB;
                else { fprintf(stderr, "Unknown allocator: %s\n", optarg); return 1; }
                break;
            case 'f':
                if (strcmp(optarg, "json") == 0) format = HV_FMT_JSON;
                else if (strcmp(optarg, "graphml") == 0) format = HV_FMT_GRAPHML;
                else if (strcmp(optarg, "summary") == 0) format = HV_FMT_SUMMARY;
                else if (strcmp(optarg, "raw") == 0) format = HV_FMT_RAW;
                else { fprintf(stderr, "Unknown format: %s\n", optarg); return 1; }
                break;
            case 'o': output_file = optarg; break;
            case 'j': format = HV_FMT_JSON; break;
            case 'g': format = HV_FMT_GRAPHML; break;
            case 's': format = HV_FMT_SUMMARY; break;
            case 'C': cache_name = optarg; break;
            case 'A': arena_index = strtoull(optarg, NULL, 10); break;
            case 'B': {
                /* Parse bin type,index (e.g., "fast,0" "unsorted,0" "small,1" "large,2") */
                char *comma = strchr(optarg, ',');
                if (!comma) { fprintf(stderr, "Invalid bin format: %s (use type,index)\n", optarg); return 1; }
                *comma = '\0';
                if (strcmp(optarg, "fast") == 0) bin_type = HV_GLIBC_BIN_FAST;
                else if (strcmp(optarg, "unsorted") == 0) bin_type = HV_GLIBC_BIN_UNSORTED;
                else if (strcmp(optarg, "small") == 0) bin_type = HV_GLIBC_BIN_SMALL;
                else if (strcmp(optarg, "large") == 0) bin_type = HV_GLIBC_BIN_LARGE;
                else { fprintf(stderr, "Unknown bin type: %s\n", optarg); return 1; }
                bin_index = strtoull(comma + 1, NULL, 10);
                break;
            }
            case 1000: pretty = 1; break;
            case 1001: include_data = 1; break;
            case 1002: data_limit = strtoull(optarg, NULL, 10); break;
            case 'h': print_usage(argv[0]); return 0;
            case 1003: print_version(); return 0;
            default: print_usage(argv[0]); return 1;
        }
    }

    if (!pid_str && !core_file && !vmcore_file) {
        fprintf(stderr, "Error: One of --pid, --core, or --vmcore required\n");
        print_usage(argv[0]);
        return 1;
    }

    hv_context_t *ctx = NULL;
    hv_error_t err = HV_OK;

    if (pid_str) {
        pid_t pid = (pid_t)strtoul(pid_str, NULL, 10);
        ctx = hv_open_pid(pid, allocator);
    } else if (core_file) {
        ctx = hv_open_core(core_file, allocator);
    } else if (vmcore_file) {
        ctx = hv_open_vmcore(vmcore_file, vmlinux_file);
    }

    if (!ctx) {
        err = hv_last_error(ctx);
        fprintf(stderr, "Error opening context: %s\n", hv_strerror(err));
        return 1;
    }

    hv_output_opts_t opts = {
        .format = format,
        .out = output_file ? fopen(output_file, "w") : stdout,
        .pretty = pretty,
        .include_metadata = 1,
        .include_data = include_data,
        .data_limit = data_limit,
    };

    if (!opts.out) {
        fprintf(stderr, "Error: Cannot open output file: %s\n", output_file);
        hv_close(ctx);
        return 1;
    }

    /* Collect and dump stats */
    hv_stats_t *stats = hv_stats_new();
    if (hv_collect_stats(ctx, stats) == 0) {
        hv_dump_stats(stats, &opts);
    }
    hv_stats_free(stats);

    /* Dump specific arena/cache/bin if requested */
    switch (allocator) {
        case HV_ALLOC_GLIBC: {
            if (bin_type != HV_GLIBC_BIN_UNSORTED || bin_index != 0) {
                /* Dump specific bin */
                hv_arena_t *arena = (arena_index == 0) ? hv_glibc_main_arena(ctx) : hv_glibc_thread_arena(ctx, arena_index);
                if (arena) {
                    hv_bin_t *bin = hv_glibc_get_bin(arena, bin_type, bin_index);
                    if (bin) {
                        hv_glibc_iterate_bin(bin, [](hv_chunk_t *chunk, void *user) {
                            hv_output_opts_t *opts = user;
                            FILE *out = opts->out;
                            fprintf(out, "Chunk: addr=0x%lx size=%zu free=%d mmap=%d\n",
                                    hv_chunk_addr(chunk), hv_chunk_size(chunk),
                                    hv_chunk_is_free(chunk), hv_chunk_is_mmap(chunk));
                            return 0;
                        }, &opts);
                        free(bin);
                    }
                    free(arena);
                }
            } else if (arena_index > 0) {
                /* Dump specific arena */
                hv_arena_t *arena = hv_glibc_thread_arena(ctx, arena_index);
                if (arena) {
                    hv_dump_arena(arena, &opts);
                    free(arena);
                }
            } else {
                /* Dump all arenas */
                size_t n = hv_glibc_arena_count(ctx);
                for (size_t i = 0; i < n; i++) {
                    hv_arena_t *arena = (i == 0) ? hv_glibc_main_arena(ctx) : hv_glibc_thread_arena(ctx, i);
                    if (arena) {
                        hv_dump_arena(arena, &opts);
                        free(arena);
                    }
                }
            }
            break;
        }
        case HV_ALLOC_JEMALLOC: {
            if (arena_index > 0) {
                hv_arena_t *arena = hv_jemalloc_arena(ctx, arena_index);
                if (arena) {
                    hv_dump_arena(arena, &opts);
                    free(arena);
                }
            } else {
                size_t n = hv_jemalloc_arena_count(ctx);
                for (size_t i = 0; i < n; i++) {
                    hv_arena_t *arena = hv_jemalloc_arena(ctx, i);
                    if (arena) {
                        hv_dump_arena(arena, &opts);
                        free(arena);
                    }
                }
            }
            break;
        }
        case HV_ALLOC_SLAB: {
            if (cache_name) {
                hv_cache_t *cache = hv_slab_find_cache(ctx, cache_name);
                if (cache) {
                    hv_dump_cache(cache, &opts);
                    free(cache->name);
                    free(cache);
                }
            } else {
                hv_slab_iterate_caches(ctx, [](hv_cache_t *cache, void *user) {
                    hv_output_opts_t *opts = user;
                    hv_dump_cache(cache, opts);
                    return 0;
                }, &opts);
            }
            break;
        }
    }

    if (opts.out != stdout) fclose(opts.out);
    hv_close(ctx);

    return 0;
}