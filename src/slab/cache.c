#include "../../include/heapviz.h"
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Linux Kernel Slab (SLUB/SLAB/SLOB) Structures
 * ============================================================================

 * Key structures (Linux 5.15+):
 *   struct kmem_cache {
 *       struct kmem_cache_cpu *cpu_slab;
 *       slab_flags_t flags;
 *       unsigned long min_partial;
 *       unsigned int size;          // Object size
 *       unsigned int object_size;   // Original object size
 *       unsigned int align;
 *       unsigned int red_left_pad;
 *       const char *name;
 *       struct list_head list;
 *       struct kmem_cache_node *node[MAX_NUMNODES];
 *       // ... many more fields
 *   }
 *
 *   struct kmem_cache_cpu {
 *       void **freelist;
 *       struct page *page;
 *       struct page *partial;
 *       // ... stats
 *   }
 *
 *   struct page {
 *       unsigned long flags;
 *       union {
 *           struct {
 *               struct list_head lru;
 *               struct page *next;
 *           };
 *           // ...
 *       };
 *       struct page *freelist;
 *       unsigned int inuse;
 *       unsigned int objects;
 *       // ...
 *   }
 *
 *   struct kmem_cache_node {
 *       spinlock_t list_lock;
 *       struct list_head partial;
 *       unsigned long nr_partial;
 *       // ...
 *   }
*/

/* ============================================================================
 * Offsets - Resolved via vmlinux + kallsyms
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
    size_t off_cache_align;
    size_t off_cache_name;
    size_t off_cache_list;
    size_t off_cache_node;

    size_t off_page_flags;
    size_t off_page_freelist;
    size_t off_page_inuse;
    size_t off_page_objects;
    size_t off_page_lru_next;
    size_t off_page_lru_prev;

    size_t off_node_lock;
    size_t off_node_partial;
    size_t off_node_nr_partial;

    size_t off_cpu_freelist;
    size_t off_cpu_page;
    size_t off_cpu_partial;

    /* List head offsets */
    size_t off_list_next;
    size_t off_list_prev;
} slab_offsets_t;

/* ============================================================================
 * Cache Object
 * ============================================================================/

struct hv_cache {
    hv_context_t *ctx;
    slab_offsets_t *offs;
    uint64_t addr;
    char *name;
};

/* ============================================================================
 * Slab Object
 * ============================================================================/

struct hv_slab {
    hv_cache_t *cache;
    uint64_t page_addr;
    int is_partial;
    int is_full;
    size_t inuse;
    size_t objects;
};

/* ============================================================================
 * Object
 * ============================================================================/

struct hv_object {
    hv_slab_t *slab;
    uint64_t addr;
    int is_free;
    uint64_t freelist_next;
};

/* ============================================================================
 * Offset Resolution
 * ============================================================================/

static slab_offsets_t *resolve_slab_offsets(hv_context_t *ctx) {
    slab_offsets_t *offs = calloc(1, sizeof(slab_offsets_t));
    if (!offs) return NULL;

    /* Try DWARF if available */
    void *dwctx = hv_dwctx_get(ctx);
    if (dwctx) {
        extern size_t dw_offsetof(void *dwctx, const char *struct_name, const char *member);
        extern size_t dw_sizeof(void *dwctx, const char *name);

        offs->kmem_cache_size = dw_sizeof(dwctx, "kmem_cache");
        offs->page_size = dw_sizeof(dwctx, "page");
        offs->kmem_cache_cpu_size = dw_sizeof(dwctx, "kmem_cache_cpu");
        offs->kmem_cache_node_size = dw_sizeof(dwctx, "kmem_cache_node");

        offs->off_cache_cpu_slab = dw_offsetof(dwctx, "kmem_cache", "cpu_slab");
        offs->off_cache_flags = dw_offsetof(dwctx, "kmem_cache", "flags");
        offs->off_cache_min_partial = dw_offsetof(dwctx, "kmem_cache", "min_partial");
        offs->off_cache_size = dw_offsetof(dwctx, "kmem_cache", "size");
        offs->off_cache_object_size = dw_offsetof(dwctx, "kmem_cache", "object_size");
        offs->off_cache_align = dw_offsetof(dwctx, "kmem_cache", "align");
        offs->off_cache_name = dw_offsetof(dwctx, "kmem_cache", "name");
        offs->off_cache_list = dw_offsetof(dwctx, "kmem_cache", "list");
        offs->off_cache_node = dw_offsetof(dwctx, "kmem_cache", "node");

        offs->off_page_flags = dw_offsetof(dwctx, "page", "flags");
        offs->off_page_freelist = dw_offsetof(dwctx, "page", "freelist");
        offs->off_page_inuse = dw_offsetof(dwctx, "page", "inuse");
        offs->off_page_objects = dw_offsetof(dwctx, "page", "objects");
        offs->off_page_lru_next = dw_offsetof(dwctx, "page", "lru.next");
        offs->off_page_lru_prev = dw_offsetof(dwctx, "page", "lru.prev");

        offs->off_node_lock = dw_offsetof(dwctx, "kmem_cache_node", "list_lock");
        offs->off_node_partial = dw_offsetof(dwctx, "kmem_cache_node", "partial");
        offs->off_node_nr_partial = dw_offsetof(dwctx, "kmem_cache_node", "nr_partial");

        offs->off_cpu_freelist = dw_offsetof(dwctx, "kmem_cache_cpu", "freelist");
        offs->off_cpu_page = dw_offsetof(dwctx, "kmem_cache_cpu", "page");
        offs->off_cpu_partial = dw_offsetof(dwctx, "kmem_cache_cpu", "partial");

        offs->off_list_next = dw_offsetof(dwctx, "list_head", "next");
        offs->off_list_prev = dw_offsetof(dwctx, "list_head", "prev");
    } else {
        /* Approximate offsets for Linux 6.x x86_64 SLUB */
        offs->kmem_cache_size = 0x200;
        offs->page_size = 0x40;
        offs->kmem_cache_cpu_size = 0x30;
        offs->kmem_cache_node_size = 0x80;

        offs->off_cache_cpu_slab = 0x0;
        offs->off_cache_flags = 0x8;
        offs->off_cache_min_partial = 0x10;
        offs->off_cache_size = 0x18;
        offs->off_cache_object_size = 0x1c;
        offs->off_cache_align = 0x20;
        offs->off_cache_name = 0x28;
        offs->off_cache_list = 0x30;
        offs->off_cache_node = 0x40;

        offs->off_page_flags = 0x0;
        offs->off_page_freelist = 0x10;
        offs->off_page_inuse = 0x28;
        offs->off_page_objects = 0x2c;
        offs->off_page_lru_next = 0x18;
        offs->off_page_lru_prev = 0x20;

        offs->off_node_lock = 0x0;
        offs->off_node_partial = 0x10;
        offs->off_node_nr_partial = 0x20;

        offs->off_cpu_freelist = 0x0;
        offs->off_cpu_page = 0x8;
        offs->off_cpu_partial = 0x10;

        offs->off_list_next = 0x0;
        offs->off_list_prev = 0x8;
    }

    return offs;
}

/* ============================================================================
 * Symbol Resolution for Kernel
 * ============================================================================/

static uint64_t find_kallsyms(hv_context_t *ctx, const char *name) {
    /* In vmcore, use kallsyms_lookup_name equivalent or parse __kallsyms */
    /* For live kernel, read /proc/kallsyms */
    return hv_resolve_symbol(ctx, name);
}

/* ============================================================================
 * Cache API
 * ============================================================================/

hv_cache_t *hv_slab_find_cache(hv_context_t *ctx, const char *name) {
    slab_offsets_t *offs = resolve_slab_offsets(ctx);
    if (!offs) return NULL;

    /* Find kmem_cache list head */
    uint64_t slab_caches = find_kallsyms(ctx, "slab_caches");
    if (slab_caches == 0) {
        free(offs);
        return NULL;
    }

    /* Traverse list_head */
    uint64_t next = 0;
    hv_read_mem(ctx, slab_caches, &next, 8);
    hv_read_mem(ctx, slab_caches + 8, &next, 8);  // First entry

    while (next != slab_caches && next != 0) {
        /* Cache is at container_of(list, kmem_cache, list) */
        uint64_t cache_addr = next - offs->off_cache_list;

        /* Read name pointer */
        uint64_t name_ptr = 0;
        hv_read_mem(ctx, cache_addr + offs->off_cache_name, &name_ptr, 8);
        if (name_ptr) {
            char cache_name[128] = {0};
            hv_read_mem(ctx, name_ptr, cache_name, sizeof(cache_name) - 1);
            if (strcmp(cache_name, name) == 0) {
                hv_cache_t *cache = calloc(1, sizeof(hv_cache_t));
                cache->ctx = ctx;
                cache->offs = offs;
                cache->addr = cache_addr;
                cache->name = strdup(name);
                return cache;
            }
        }

        /* Next entry */
        uint64_t list_next = 0;
        hv_read_mem(ctx, next, &list_next, 8);
        next = list_next;
    }

    free(offs);
    return NULL;
}

/* Free cache and its offsets */
void hv_cache_free(hv_cache_t *cache) {
    if (!cache) return;
    free(cache->name);
    free(cache->offs);
    free(cache);
}

void hv_slab_iterate_caches(hv_context_t *ctx, hv_cache_cb cb, void *user) {
    slab_offsets_t *offs = resolve_slab_offsets(ctx);
    if (!offs) return;

    uint64_t slab_caches = find_kallsyms(ctx, "slab_caches");
    if (slab_caches == 0) {
        free(offs);
        return;
    }

    uint64_t next = 0;
    hv_read_mem(ctx, slab_caches, &next, 8);
    hv_read_mem(ctx, slab_caches + 8, &next, 8);

    while (next != slab_caches && next != 0) {
        uint64_t cache_addr = next - offs->off_cache_list;
        uint64_t name_ptr = 0;
        hv_read_mem(ctx, cache_addr + offs->off_cache_name, &name_ptr, 8);

        char cache_name[128] = {0};
        if (name_ptr) hv_read_mem(ctx, name_ptr, cache_name, sizeof(cache_name) - 1);

        hv_cache_t *cache = calloc(1, sizeof(hv_cache_t));
        cache->ctx = ctx;
        cache->offs = offs;
        cache->addr = cache_addr;
        cache->name = strdup(cache_name);

        if (cb(cache, user) != 0) {
            free(cache->name);
            free(cache);
            break;
        }

        free(cache->name);
        free(cache);

        uint64_t list_next = 0;
        hv_read_mem(ctx, next, &list_next, 8);
        next = list_next;
    }

    free(offs);
}

const char *hv_cache_name(const hv_cache_t *cache) {
    return cache->name;
}

size_t hv_cache_object_size(const hv_cache_t *cache) {
    uint32_t size = 0;
    hv_read_mem(cache->ctx, cache->addr + cache->offs->off_cache_object_size, &size, 4);
    return size;
}

size_t hv_cache_slab_order(const hv_cache_t *cache) {
    /* Calculate from size */
    size_t obj_size = hv_cache_object_size(cache);
    /* order = fls(obj_size * objects_per_slab - 1) - PAGE_SHIFT */
    return 0;  // Simplified
}

unsigned int hv_cache_flags(const hv_cache_t *cache) {
    uint64_t flags = 0;
    hv_read_mem(cache->ctx, cache->addr + cache->offs->off_cache_flags, &flags, 8);
    return (unsigned int)flags;
}

uint64_t hv_cache_addr(const hv_cache_t *cache) {
    return cache->addr;
}

/* ============================================================================
 * Slab Iteration
 * ============================================================================/

void hv_cache_iterate_slabs(hv_cache_t *cache, hv_slab_cb cb, void *user) {
    slab_offsets_t *offs = cache->offs;

    /* Iterate per-node partial lists */
    for (int node = 0; node < 2; node++) {  // Simplified: assume 1-2 nodes
        uint64_t node_ptr = 0;
        hv_read_mem(cache->ctx, cache->addr + offs->off_cache_node + node * 8, &node_ptr, 8);
        if (!node_ptr) continue;

        uint64_t partial_list = 0;
        hv_read_mem(cache->ctx, node_ptr + offs->off_node_partial, &partial_list, 8);

        uint64_t list_head = partial_list + offs->off_page_lru_next;
        uint64_t next = 0;
        hv_read_mem(cache->ctx, partial_list, &next, 8);

        while (next != partial_list && next != 0) {
            uint64_t page_addr = next - offs->off_page_lru_next;

            hv_slab_t *slab = calloc(1, sizeof(hv_slab_t));
            slab->cache = cache;
            slab->page_addr = page_addr;

            uint32_t inuse = 0, objects = 0;
            hv_read_mem(cache->ctx, page_addr + offs->off_page_inuse, &inuse, 4);
            hv_read_mem(cache->ctx, page_addr + offs->off_page_objects, &objects, 4);
            slab->inuse = inuse;
            slab->objects = objects;
            slab->is_partial = (inuse > 0 && inuse < objects);
            slab->is_full = (inuse == objects);

            if (cb(slab, user) != 0) {
                free(slab);
                break;
            }
            free(slab);

            uint64_t list_next = 0;
            hv_read_mem(cache->ctx, next, &list_next, 8);
            next = list_next;
        }
    }
}

uint64_t hv_slab_addr(const hv_slab_t *slab) {
    return slab->page_addr;
}

int hv_slab_is_partial(const hv_slab_t *slab) {
    return slab->is_partial;
}

int hv_slab_is_full(const hv_slab_t *slab) {
    return slab->is_full;
}

int hv_slab_is_free(const hv_slab_t *slab) {
    return slab->inuse == 0;
}

size_t hv_slab_inuse(const hv_slab_t *slab) {
    return slab->inuse;
}

size_t hv_slab_objects(const hv_slab_t *slab) {
    return slab->objects;
}

/* ============================================================================
 * Object Iteration
 * ============================================================================/

void hv_slab_iterate_objects(hv_slab_t *slab, hv_object_cb cb, void *user) {
    slab_offsets_t *offs = slab->cache->offs;
    size_t obj_size = hv_cache_object_size(slab->cache);

    uint64_t freelist = 0;
    hv_read_mem(slab->cache->ctx, slab->page_addr + offs->off_page_freelist, &freelist, 8);

    /* Iterate all object slots in slab */
    size_t objects = slab->objects;
    uint64_t page_base = slab->page_addr + 0x1000;  // page struct + objects start

    for (size_t i = 0; i < objects; i++) {
        uint64_t obj_addr = page_base + i * obj_size;
        int is_free = 0;

        /* Check if in freelist */
        uint64_t fl = freelist;
        while (fl != 0) {
            if (fl == obj_addr) { is_free = 1; break; }
            uint64_t next_fl = 0;
            hv_read_mem(slab->cache->ctx, fl, &next_fl, 8);
            fl = next_fl;
        }

        hv_object_t *obj = calloc(1, sizeof(hv_object_t));
        obj->slab = slab;
        obj->addr = obj_addr;
        obj->is_free = is_free;
        obj->freelist_next = 0;  // Would need to read next pointer

        if (cb(obj, user) != 0) {
            free(obj);
            break;
        }
        free(obj);
    }
}

uint64_t hv_object_addr(const hv_object_t *obj) {
    return obj->addr;
}

int hv_object_is_free(const hv_object_t *obj) {
    return obj->is_free;
}

uint64_t hv_object_freelist_next(const hv_object_t *obj) {
    return obj->freelist_next;
}

/* ============================================================================
 * Per-CPU Slabs (SLUB)
 * ============================================================================/

void hv_slab_iterate_cpu_slabs(hv_cache_t *cache, hv_slab_cb cb, void *user) {
    slab_offsets_t *offs = cache->offs;

    uint64_t cpu_slab_ptr = 0;
    hv_read_mem(cache->ctx, cache->addr + offs->off_cache_cpu_slab, &cpu_slab_ptr, 8);
    if (!cpu_slab_ptr) return;

    /* cpu_slab is per-CPU array */
    /* For each CPU, read kmem_cache_cpu */
    /* Simplified: just show concept */
    (void)cb; (void)user;
}