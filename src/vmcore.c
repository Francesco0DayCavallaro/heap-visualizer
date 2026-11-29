#include "../include/heapviz.h"
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <elf.h>
#include <gelf.h>
#include <libelf.h>

/* ============================================================================
 * Sparse VMCore Reader
 * ============================================================================

 * Handles large vmcore files (GBs) via sparse mmap + ELF PT_LOAD parsing.
 * Supports: kdump (ELF vmcore), /proc/kcore (live kernel), makedumpfile (compressed)
*/

/* ============================================================================
 * VMCore Memory Range
 * ============================================================================/

typedef struct {
    uint64_t vaddr;       // Virtual address (for ELF vmcore)
    uint64_t paddr;       // Physical address
    uint64_t size;        // Size in bytes
    uint64_t file_off;    // Offset in vmcore file
    int is_mapped;        // Currently mmap'd
    void *map_addr;       // Mapped address
} vmcore_range_t;

typedef struct {
    int fd;
    size_t nranges;
    vmcore_range_t *ranges;
    uint64_t total_size;
    Elf *elf;
    GElf_Ehdr ehdr;
} vmcore_t;

/* ============================================================================
 * ELF VMCore Parsing (kdump format)
 * ============================================================================/

static int parse_elf_vmcore(vmcore_t *vc) {
    vc->elf = elf_begin(vc->fd, ELF_C_READ, NULL);
    if (!vc->elf) return -1;

    if (gelf_getehdr(vc->elf, &vc->ehdr) == NULL) {
        elf_end(vc->elf);
        return -1;
    }

    if (vc->ehdr.e_type != ET_CORE) {
        elf_end(vc->elf);
        return -1;
    }

    size_t phnum = 0;
    elf_getphdrnum(vc->elf, &phnum);

    vc->ranges = calloc(phnum, sizeof(vmcore_range_t));
    vc->nranges = 0;
    vc->total_size = 0;

    for (size_t i = 0; i < phnum; i++) {
        GElf_Phdr phdr;
        if (gelf_getphdr(vc->elf, i, &phdr) == NULL) continue;

        if (phdr.p_type != PT_LOAD) continue;

        vmcore_range_t *r = &vc->ranges[vc->nranges++];
        r->vaddr = phdr.p_vaddr;
        r->paddr = phdr.p_paddr;  // Physical address in vmcore
        r->size = phdr.p_memsz;
        r->file_off = phdr.p_offset;
        r->is_mapped = 0;
        r->map_addr = NULL;

        vc->total_size += phdr.p_memsz;
    }

    /* Sort by paddr for binary search */
    qsort(vc->ranges, vc->nranges, sizeof(vmcore_range_t),
          (int(*)(const void*,const void*))[](const void *a, const void *b) {
              uint64_t pa = ((vmcore_range_t*)a)->paddr;
              uint64_t pb = ((vmcore_range_t*)b)->paddr;
              return (pa > pb) - (pa < pb);
          });

    return 0;
}

/* ============================================================================
 * /proc/kcore Parsing (live kernel)
 * ============================================================================/

static int parse_proc_kcore(vmcore_t *vc) {
    /* /proc/kcore is ELF core format with PT_LOAD segments
     * representing kernel virtual memory */
    return parse_elf_vmcore(vc);
}

/* ============================================================================
 * makedumpfile (compressed) - Stub
 * ============================================================================/

static int parse_makedumpfile(vmcore_t *vc) {
    /* Would need libmakedumpfile or parse header manually */
    return -1;
}

/* ============================================================================
 * Range Mapping (Lazy mmap)
 * ============================================================================/

static vmcore_range_t *find_range(vmcore_t *vc, uint64_t paddr) {
    size_t lo = 0, hi = vc->nranges;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (vc->ranges[mid].paddr + vc->ranges[mid].size <= paddr)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo < vc->nranges && vc->ranges[lo].paddr <= paddr &&
        paddr < vc->ranges[lo].paddr + vc->ranges[lo].size)
        return &vc->ranges[lo];
    return NULL;
}

static int map_range(vmcore_t *vc, vmcore_range_t *r) {
    if (r->is_mapped) return 0;

    /* Map with MAP_PRIVATE to avoid modifying vmcore */
    void *addr = mmap(NULL, r->size, PROT_READ, MAP_PRIVATE, vc->fd, r->file_off);
    if (addr == MAP_FAILED) return -1;

    r->map_addr = addr;
    r->is_mapped = 1;
    return 0;
}

static void unmap_range(vmcore_range_t *r) {
    if (r->is_mapped) {
        munmap(r->map_addr, r->size);
        r->map_addr = NULL;
        r->is_mapped = 0;
    }
}

/* ============================================================================
 * Public API
 * ============================================================================/

vmcore_t *vmcore_open(const char *path) {
    vmcore_t *vc = calloc(1, sizeof(vmcore_t));
    if (!vc) return NULL;

    vc->fd = open(path, O_RDONLY);
    if (vc->fd < 0) {
        free(vc);
        return NULL;
    }

    /* Try ELF first */
    if (parse_elf_vmcore(vc) == 0 && vc->nranges > 0) {
        return vc;
    }

    /* Fallback: maybe it's /proc/kcore */
    lseek(vc->fd, 0, SEEK_SET);
    if (parse_proc_kcore(vc) == 0 && vc->nranges > 0) {
        return vc;
    }

    /* Try compressed */
    lseek(vc->fd, 0, SEEK_SET);
    if (parse_makedumpfile(vc) == 0 && vc->nranges > 0) {
        return vc;
    }

    close(vc->fd);
    free(vc->ranges);
    free(vc);
    return NULL;
}

void vmcore_close(vmcore_t *vc) {
    if (!vc) return;
    for (size_t i = 0; i < vc->nranges; i++) {
        unmap_range(&vc->ranges[i]);
    }
    free(vc->ranges);
    if (vc->elf) elf_end(vc->elf);
    close(vc->fd);
    free(vc);
}

ssize_t vmcore_read(vmcore_t *vc, uint64_t paddr, void *buf, size_t len) {
    size_t total_read = 0;
    uint8_t *dst = buf;

    while (total_read < len) {
        vmcore_range_t *r = find_range(vc, paddr);
        if (!r) break;

        if (map_range(vc, r) != 0) break;

        size_t offset = paddr - r->paddr;
        size_t avail = r->size - offset;
        size_t to_read = (len - total_read < avail) ? (len - total_read) : avail;

        memcpy(dst + total_read, (uint8_t *)r->map_addr + offset, to_read);
        total_read += to_read;
        paddr += to_read;
    }

    return total_read ? (ssize_t)total_read : -1;
}

/* Virtual address read (for ELF vmcore with kernel virtual mapping) */
ssize_t vmcore_read_virt(vmcore_t *vc, uint64_t vaddr, void *buf, size_t len) {
    /* In kdump ELF vmcore, p_paddr in PT_LOAD = physical address
     * but we often want to read by virtual address.
     * Need to build vaddr->paddr mapping from kernel page tables
     * or use the identity mapping region (PAGE_OFFSET). */

    /* For x86_64 Linux, kernel virtual addresses map to physical via:
     * - Direct mapping: PAGE_OFFSET (typically 0xffff880000000000) -> physical 0
     * - Linear mapping: __START_KERNEL_map (0xffffffff80000000) -> physical
     * - Module space, vmalloc space, etc.
     *
     * Real impl: parse kernel page tables from vmcore (PGD from CPU notes)
     * For now, try direct mapping heuristic */

    /* Try direct mapping: if vaddr >= PAGE_OFFSET, subtract PAGE_OFFSET */
    const uint64_t PAGE_OFFSET = 0xffff880000000000ULL;
    const uint64_t KERNEL_MAP_BASE = 0xffffffff80000000ULL;

    uint64_t paddr = vaddr;
    if (vaddr >= PAGE_OFFSET && vaddr < PAGE_OFFSET + (1ULL << 40)) {
        paddr = vaddr - PAGE_OFFSET;
    } else if (vaddr >= KERNEL_MAP_BASE) {
        paddr = vaddr - KERNEL_MAP_BASE;
    }

    return vmcore_read(vc, paddr, buf, len);
}

/* ============================================================================
 * Integration with hv_context
 * ============================================================================/

/* In core.c, extend hv_context_t:
 *   vmcore_t *vmcore;
 *
 * In hv_open_vmcore:
 *   ctx->vmcore = vmcore_open(path);
 *   ctx->allocator_data = dw_resolve_slab(dw_open(vmlinux_path, NULL));
 *
 * In hv_read_mem (HV_BACKEND_VMCORE):
 *   return vmcore_read(ctx->vmcore, addr, buf, len);
 */