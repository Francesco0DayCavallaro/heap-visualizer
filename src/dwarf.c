#include "../include/heapviz.h"
#include <stdlib.h>
#include <string.h>
#include <elf.h>
#include <gelf.h>
#include <libdw.h>
#include <libdwfl.h>

/* ============================================================================
 * DWARF-Based Offset Resolution
 * ============================================================================

 * Resolves structure layouts at runtime from debug info.
 * Works for: glibc (libc.so.6), jemalloc (libjemalloc.so), kernel (vmlinux)
 * Requires: debug symbols (DWARF) in target binary or separate .debug file
*/

/* ============================================================================
 * Type Database
 * ============================================================================/

typedef struct {
    const char *name;
    size_t size;
    size_t align;
    struct {
        const char *name;
        size_t offset;
        size_t size;
        int is_pointer;
        int is_array;
        size_t array_count;
    } *members;
    size_t nmembers;
} dw_type_t;

typedef struct {
    Dwfl *dwfl;
    Dwfl_Module *main_module;
    GElf_Addr base_addr;
    dw_type_t *types;
    size_t ntypes;
} dw_context_t;

/* ============================================================================
 * DWARF Context
 * ============================================================================/

dw_context_t *dw_open(const char *binary_path, const char *debug_path) {
    dw_context_t *ctx = calloc(1, sizeof(dw_context_t));
    if (!ctx) return NULL;

    Dwfl_Callbacks callbacks = {
        .find_elf = dwfl_linux_find_elf,
        .find_debuginfo = dwfl_standard_find_debuginfo,
        .debuginfo_path = debug_path ? (const char*[]){debug_path, NULL} : NULL,
    };

    ctx->dwfl = dwfl_begin(&callbacks);
    if (!ctx->dwfl) {
        free(ctx);
        return NULL;
    }

    ctx->main_module = dwfl_report_elf(ctx->dwfl, NULL, "", binary_path, -1);
    if (!ctx->main_module) {
        dwfl_end(ctx->dwfl);
        free(ctx);
        return NULL;
    }

    if (dwfl_report_end(ctx->dwfl, NULL, NULL) != 0) {
        dwfl_end(ctx->dwfl);
        free(ctx);
        return NULL;
    }

    ctx->base_addr = dwfl_module_get_addr(ctx->main_module);
    return ctx;
}

void dw_close(dw_context_t *ctx) {
    if (ctx) {
        dwfl_end(ctx->dwfl);
        free(ctx->types);
        free(ctx);
    }
}

/* ============================================================================
 * Type Lookup
 * ============================================================================/

static Dwarf_Die *find_type_die(dw_context_t *ctx, const char *name) {
    Dwfl_Module *mod = ctx->main_module;
    Dwarf_Die *cu_die = NULL;

    while ((cu_die = dwfl_module_nextcu(mod, cu_die, NULL)) != NULL) {
        Dwarf_Die die_mem;
        Dwarf_Die *die = dwarf_child(cu_die, &die_mem);
        while (die) {
            const char *dname = dwarf_diename(die);
            if (dname && strcmp(dname, name) == 0) {
                int tag = dwarf_tag(die);
                if (tag == DW_TAG_structure_type || tag == DW_TAG_class_type ||
                    tag == DW_TAG_typedef || tag == DW_TAG_pointer_type) {
                    return die;
                }
            }
            die = dwarf_siblingof(die);
        }
    }
    return NULL;
}

static int resolve_struct_members(dw_context_t *ctx, Dwarf_Die *type_die, dw_type_t *out) {
    Dwarf_Die member_mem;
    Dwarf_Die *member = dwarf_child(type_die, &member_mem);
    size_t capacity = 16;
    out->members = calloc(capacity, sizeof(out->members[0]));
    out->nmembers = 0;

    while (member) {
        int tag = dwarf_tag(member);
        if (tag == DW_TAG_member) {
            const char *mname = dwarf_diename(member);
            if (!mname) { member = dwarf_siblingof(member); continue; }

            Dwarf_Attribute attr_mem;
            Dwarf_Attribute *attr = dwarf_attr(member, DW_AT_data_member_location, &attr_mem);
            size_t offset = 0;
            if (attr) {
                Dwarf_Op *op;
                int nops = dwarf_getlocation_attr(&attr, &op);  // Pass address of pointer
                if (nops > 0 && op->atom == DW_OP_plus_uconst) {
                    offset = op->number;
                }
            }

            /* Get member type size */
            Dwarf_Attribute type_attr_mem;
            Dwarf_Attribute *type_attr = dwarf_attr(member, DW_AT_type, &type_attr_mem);
            size_t msize = 0;
            if (type_attr) {
                Dwarf_Die type_die_mem;
                if (dwarf_formref_die(type_attr, &type_die_mem) == 0) {
                    msize = dwarf_typesize(&type_die_mem);
                }
            }

            if (out->nmembers >= capacity) {
                capacity *= 2;
                out->members = realloc(out->members, capacity * sizeof(out->members[0]));
            }

            out->members[out->nmembers].name = strdup(mname);
            out->members[out->nmembers].offset = offset;
            out->members[out->nmembers].size = msize;
            out->members[out->nmembers].is_pointer = 0;  // Would need to check type
            out->nmembers++;
        }
        member = dwarf_siblingof(member);
    }
    return 0;
}

dw_type_t *dw_get_type(dw_context_t *ctx, const char *name) {
    Dwarf_Die *die = find_type_die(ctx, name);
    if (!die) return NULL;

    dw_type_t *type = calloc(1, sizeof(dw_type_t));
    type->name = strdup(name);
    type->size = dwarf_typesize(die);
    type->align = 0;  // Would need DW_AT_alignment

    resolve_struct_members(ctx, die, type);
    return type;
}

/* ============================================================================
 * Offset Queries
 * ============================================================================/

size_t dw_offsetof(dw_context_t *ctx, const char *struct_name, const char *member_name) {
    dw_type_t *type = dw_get_type(ctx, struct_name);
    if (!type) return (size_t)-1;

    for (size_t i = 0; i < type->nmembers; i++) {
        if (strcmp(type->members[i].name, member_name) == 0) {
            size_t off = type->members[i].offset;
            /* Free type cache or keep for reuse */
            return off;
        }
    }
    return (size_t)-1;
}

size_t dw_sizeof(dw_context_t *ctx, const char *type_name) {
    dw_type_t *type = dw_get_type(ctx, type_name);
    if (!type) return 0;
    return type->size;
}

/* ============================================================================
 * Glibc-Specific Resolvers
 * ============================================================================/

typedef struct {
    size_t malloc_state_size;
    size_t malloc_chunk_size;
    size_t heap_info_size;

    size_t off_main_arena_mutex;
    size_t off_main_arena_flags;
    size_t off_main_arena_fastbins;
    size_t off_main_arena_top;
    size_t off_main_arena_last_remainder;
    size_t off_main_arena_bins;
    size_t off_main_arena_binmap;
    size_t off_main_arena_next;
    size_t off_main_arena_attached_threads;
    size_t off_main_arena_system_mem;

    size_t off_chunk_prev_size;
    size_t off_chunk_size;
    size_t off_chunk_fd;
    size_t off_chunk_bk;
    size_t off_chunk_fd_nextsize;
    size_t off_chunk_bk_nextsize;

    size_t off_heap_ar_ptr;
    size_t off_heap_prev;
    size_t off_heap_size;
    size_t off_heap_mprotect_size;

    int nfastbins;
    int nbins;
} glibc_layout_t;

glibc_layout_t *dw_resolve_glibc(dw_context_t *ctx) {
    glibc_layout_t *layout = calloc(1, sizeof(glibc_layout_t));

    /* malloc_state */
    size_t mstate_sz = dw_sizeof(ctx, "malloc_state");
    if (mstate_sz) layout->malloc_state_size = mstate_sz;

    layout->off_main_arena_mutex = dw_offsetof(ctx, "malloc_state", "mutex");
    layout->off_main_arena_flags = dw_offsetof(ctx, "malloc_state", "flags");
    layout->off_main_arena_fastbins = dw_offsetof(ctx, "malloc_state", "fastbinsY");
    layout->off_main_arena_top = dw_offsetof(ctx, "malloc_state", "top");
    layout->off_main_arena_last_remainder = dw_offsetof(ctx, "malloc_state", "last_remainder");
    layout->off_main_arena_bins = dw_offsetof(ctx, "malloc_state", "bins");
    layout->off_main_arena_binmap = dw_offsetof(ctx, "malloc_state", "binmap");
    layout->off_main_arena_next = dw_offsetof(ctx, "malloc_state", "next");
    layout->off_main_arena_attached_threads = dw_offsetof(ctx, "malloc_state", "attached_threads");
    layout->off_main_arena_system_mem = dw_offsetof(ctx, "malloc_state", "system_mem");

    /* malloc_chunk */
    size_t mchunk_sz = dw_sizeof(ctx, "malloc_chunk");
    if (mchunk_sz) layout->malloc_chunk_size = mchunk_sz;

    layout->off_chunk_prev_size = dw_offsetof(ctx, "malloc_chunk", "prev_size");
    layout->off_chunk_size = dw_offsetof(ctx, "malloc_chunk", "size");
    layout->off_chunk_fd = dw_offsetof(ctx, "malloc_chunk", "fd");
    layout->off_chunk_bk = dw_offsetof(ctx, "malloc_chunk", "bk");
    layout->off_chunk_fd_nextsize = dw_offsetof(ctx, "malloc_chunk", "fd_nextsize");
    layout->off_chunk_bk_nextsize = dw_offsetof(ctx, "malloc_chunk", "bk_nextsize");

    /* heap_info */
    size_t heap_sz = dw_sizeof(ctx, "heap_info");
    if (heap_sz) layout->heap_info_size = heap_sz;

    layout->off_heap_ar_ptr = dw_offsetof(ctx, "heap_info", "ar_ptr");
    layout->off_heap_prev = dw_offsetof(ctx, "heap_info", "prev");
    layout->off_heap_size = dw_offsetof(ctx, "heap_info", "size");
    layout->off_heap_mprotect_size = dw_offsetof(ctx, "heap_info", "mprotect_size");

    /* Constants from enum/defines */
    layout->nfastbins = 10;  // NFASTBINS
    layout->nbins = 128;     // NBINS

    return layout;
}

/* ============================================================================
 * Kernel SLUB Layout Resolver
 * ============================================================================/

typedef struct {
    size_t kmem_cache_size;
    size_t page_size;
    size_t kmem_cache_cpu_size;
    size_t kmem_cache_node_size;

    size_t off_cache_cpu_slab;
    size_t off_cache_flags;
    size_t off_cache_min_partial;
    size_t off_cache_size;
    size_t off_cache_object_size;
    size_t off_cache_name;
    size_t off_cache_list;
    size_t off_cache_node;

    size_t off_page_flags;
    size_t off_page_freelist;
    size_t off_page_inuse;
    size_t off_page_objects;

    size_t off_node_partial;
    size_t off_node_nr_partial;

    size_t off_cpu_freelist;
    size_t off_cpu_page;
    size_t off_cpu_partial;
} slab_layout_t;

slab_layout_t *dw_resolve_slab(dw_context_t *ctx) {
    slab_layout_t *layout = calloc(1, sizeof(slab_layout_t));

    size_t kc_sz = dw_sizeof(ctx, "kmem_cache");
    if (kc_sz) layout->kmem_cache_size = kc_sz;

    layout->off_cache_cpu_slab = dw_offsetof(ctx, "kmem_cache", "cpu_slab");
    layout->off_cache_flags = dw_offsetof(ctx, "kmem_cache", "flags");
    layout->off_cache_min_partial = dw_offsetof(ctx, "kmem_cache", "min_partial");
    layout->off_cache_size = dw_offsetof(ctx, "kmem_cache", "size");
    layout->off_cache_object_size = dw_offsetof(ctx, "kmem_cache", "object_size");
    layout->off_cache_name = dw_offsetof(ctx, "kmem_cache", "name");
    layout->off_cache_list = dw_offsetof(ctx, "kmem_cache", "list");
    layout->off_cache_node = dw_offsetof(ctx, "kmem_cache", "node");

    size_t page_sz = dw_sizeof(ctx, "page");
    if (page_sz) layout->page_size = page_sz;

    layout->off_page_flags = dw_offsetof(ctx, "page", "flags");
    layout->off_page_freelist = dw_offsetof(ctx, "page", "freelist");
    layout->off_page_inuse = dw_offsetof(ctx, "page", "inuse");
    layout->off_page_objects = dw_offsetof(ctx, "page", "objects");

    layout->off_node_partial = dw_offsetof(ctx, "kmem_cache_node", "partial");
    layout->off_node_nr_partial = dw_offsetof(ctx, "kmem_cache_node", "nr_partial");

    layout->off_cpu_freelist = dw_offsetof(ctx, "kmem_cache_cpu", "freelist");
    layout->off_cpu_page = dw_offsetof(ctx, "kmem_cache_cpu", "page");
    layout->off_cpu_partial = dw_offsetof(ctx, "kmem_cache_cpu", "partial");

    return layout;
}

/* ============================================================================
 * Jemalloc Layout Resolver
 * ============================================================================/

typedef struct {
    size_t arena_size;
    size_t bin_size;
    size_t extent_size;
    size_t tcache_size;

    size_t off_arena_bins;
    size_t off_arena_tcache;
    size_t off_arena_extent_hooks;

    size_t off_bin_lock;
    size_t off_bin_runs;
    size_t off_bin_nonfull;

    size_t off_tcache_bins;
} jemalloc_layout_t;

jemalloc_layout_t *dw_resolve_jemalloc(dw_context_t *ctx) {
    jemalloc_layout_t *layout = calloc(1, sizeof(jemalloc_layout_t));

    layout->off_arena_bins = dw_offsetof(ctx, "arena", "bins");
    layout->off_arena_tcache = dw_offsetof(ctx, "arena", "tcache");
    layout->off_arena_extent_hooks = dw_offsetof(ctx, "arena", "extent_hooks");

    layout->off_bin_lock = dw_offsetof(ctx, "bin", "lock");
    layout->off_bin_runs = dw_offsetof(ctx, "bin", "runs");
    layout->off_bin_nonfull = dw_offsetof(ctx, "bin", "nonfull");

    layout->off_tcache_bins = dw_offsetof(ctx, "tcache", "tbins");

    return layout;
}

/* ============================================================================
 * Symbol Resolution via DWARF/ELF
 * ============================================================================/

uint64_t dw_resolve_symbol(dw_context_t *ctx, const char *name) {
    if (!ctx || !ctx->main_module) return 0;

    /* Try DWARF first */
    Dwarf_Die *cu_die = NULL;
    while ((cu_die = dwfl_module_nextcu(ctx->main_module, cu_die, NULL)) != NULL) {
        Dwarf_Die die_mem;
        Dwarf_Die *die = dwarf_child(cu_die, &die_mem);
        while (die) {
            const char *dname = dwarf_diename(die);
            if (dname && strcmp(dname, name) == 0) {
                int tag = dwarf_tag(die);
                if (tag == DW_TAG_variable || tag == DW_TAG_subprogram) {
                    Dwarf_Attribute attr_mem;
                    Dwarf_Attribute *attr = dwarf_attr(die, DW_AT_location, &attr_mem);
                    if (attr) {
                        Dwarf_Op *op;
                        int nops = dwarf_getlocation_attr(attr, &op);
                        if (nops > 0) {
                            if (op->atom == DW_OP_addr) {
                                return op->number + ctx->base_addr;
                            } else if (op->atom == DW_OP_plus_uconst) {
                                return op->number + ctx->base_addr;
                            }
                        }
                    }
                }
            }
            die = dwarf_siblingof(die);
        }
    }

    /* Fallback: ELF symbol table via dwfl */
    GElf_Sym sym;
    if (dwfl_module_getsym(ctx->main_module, name, &sym, NULL) == 0) {
        return sym.st_value + ctx->base_addr;
    }

    return 0;
}

/* ============================================================================
 * Integration with hv_context
 * ============================================================================/

/* In core.c, add:
 *   dw_context_t *dwctx;
 * In hv_open_*:
 *   ctx->dwctx = dw_open(libc_path, debug_path);
 *   if (ctx->allocator == HV_ALLOC_GLIBC)
 *       ctx->allocator_data = dw_resolve_glibc(ctx->dwctx);
 *   etc.
 */