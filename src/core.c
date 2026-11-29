#include "../include/heapviz.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ptrace.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <elf.h>
#include <link.h>
#include <dlfcn.h>

/* Forward declarations for DWARF/vmcore integration */
struct dw_context;
struct vmcore;
typedef struct dw_context dw_context_t;
typedef struct vmcore vmcore_t;

dw_context_t *dw_open(const char *binary_path, const char *debug_path);
void dw_close(dw_context_t *ctx);
void *dw_resolve_glibc(dw_context_t *ctx);
void *dw_resolve_slab(dw_context_t *ctx);
void *dw_resolve_jemalloc(dw_context_t *ctx);

vmcore_t *vmcore_open(const char *path);
void vmcore_close(vmcore_t *vc);
ssize_t vmcore_read(vmcore_t *vc, uint64_t paddr, void *buf, size_t len);

/* ============================================================================
 * Internal Context Structure
 * ==========================================================================*/

struct hv_context {
    hv_allocator_t allocator;
    hv_backend_t backend;
    pid_t pid;
    int fd;                    // File descriptor for core/vmcore
    uint8_t *mem_map;          // Mapped memory (for core/vmcore)
    size_t mem_size;
    uint64_t base_addr;        // Base address offset
    void *allocator_data;      // Allocator-specific layout (from DWARF)
    dw_context_t *dwctx;       // DWARF context for offset resolution
    vmcore_t *vmcore;          // Sparse vmcore reader
    hv_error_t last_error;
};

/* ============================================================================
 * Error Handling
 * ==========================================================================*/

static void set_error(hv_context_t *ctx, hv_error_t err) {
    if (ctx) ctx->last_error = err;
}

hv_error_t hv_last_error(const hv_context_t *ctx) {
    return ctx ? ctx->last_error : HV_ERR_BACKEND;
}

const char *hv_strerror(hv_error_t err) {
    switch (err) {
        case HV_OK: return "Success";
        case HV_ERR_NOMEM: return "Out of memory";
        case HV_ERR_PERM: return "Permission denied (ptrace/root required)";
        case HV_ERR_NOSYM: return "Missing debug symbols";
        case HV_ERR_PARSE: return "Structure parsing failed";
        case HV_ERR_VERSION: return "Unsupported allocator version";
        case HV_ERR_BACKEND: return "Backend error";
        case HV_ERR_NOTFOUND: return "Not found";
        default: return "Unknown error";
    }
}

/* ============================================================================
 * PTrace Backend
 * ==========================================================================*/

static int ptrace_attach(pid_t pid) {
    if (ptrace(PTRACE_ATTACH, pid, NULL, NULL) == -1) return -1;
    int status;
    waitpid(pid, &status, 0);
    return 0;
}

static int ptrace_detach(pid_t pid) {
    return ptrace(PTRACE_DETACH, pid, NULL, NULL);
}

static ssize_t ptrace_read(pid_t pid, uint64_t addr, void *buf, size_t len) {
    size_t offset = 0;
    while (offset < len) {
        long word = ptrace(PTRACE_PEEKDATA, pid, addr + offset, NULL);
        if (word == -1 && errno != 0) return -1;
        size_t chunk = sizeof(long);
        if (offset + chunk > len) chunk = len - offset;
        memcpy((uint8_t *)buf + offset, &word, chunk);
        offset += chunk;
    }
    return len;
}

/* ============================================================================
 * Core Dump Backend (ELF)
 * ==========================================================================*/

static int core_load(const char *path, hv_context_t *ctx) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;

    Elf64_Ehdr ehdr;
    if (read(fd, &ehdr, sizeof(ehdr)) != sizeof(ehdr)) {
        close(fd);
        return -1;
    }

    if (memcmp(ehdr.e_ident, ELFMAG, SELFMAG) != 0 || ehdr.e_type != ET_CORE) {
        close(fd);
        return -1;
    }

    /* Map program headers - find PT_LOAD segments */
    Elf64_Phdr *phdrs = malloc(ehdr.e_phnum * sizeof(Elf64_Phdr));
    lseek(fd, ehdr.e_phoff, SEEK_SET);
    read(fd, phdrs, ehdr.e_phnum * sizeof(Elf64_Phdr));

    /* Calculate total memory size */
    uint64_t min_addr = UINT64_MAX, max_addr = 0;
    for (int i = 0; i < ehdr.e_phnum; i++) {
        if (phdrs[i].p_type == PT_LOAD) {
            if (phdrs[i].p_vaddr < min_addr) min_addr = phdrs[i].p_vaddr;
            if (phdrs[i].p_vaddr + phdrs[i].p_memsz > max_addr)
                max_addr = phdrs[i].p_vaddr + phdrs[i].p_memsz;
        }
    }

    size_t total_size = max_addr - min_addr;
    uint8_t *mem = mmap(NULL, total_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (mem == MAP_FAILED) {
        free(phdrs);
        close(fd);
        return -1;
    }

    /* Read each PT_LOAD segment into mapped memory */
    for (int i = 0; i < ehdr.e_phnum; i++) {
        if (phdrs[i].p_type == PT_LOAD) {
            size_t offset = phdrs[i].p_vaddr - min_addr;
            lseek(fd, phdrs[i].p_offset, SEEK_SET);
            read(fd, mem + offset, phdrs[i].p_filesz);
            /* Zero-fill BSS */
            if (phdrs[i].p_memsz > phdrs[i].p_filesz) {
                memset(mem + offset + phdrs[i].p_filesz, 0,
                       phdrs[i].p_memsz - phdrs[i].p_filesz);
            }
        }
    }

    free(phdrs);
    close(fd);

    ctx->mem_map = mem;
    ctx->mem_size = total_size;
    ctx->base_addr = min_addr;
    ctx->fd = -1;
    return 0;
}

/* ============================================================================
 * VMCore Backend (kdump)
 * ==========================================================================*/

/* Simplified - real implementation parses ELF vmcore with PT_NOTE for registers,
 * PT_LOAD for memory ranges, uses /proc/kcore or kdump vmcore format */
static int vmcore_load(const char *path, const char *vmlinux, hv_context_t *ctx) {
    (void)vmlinux;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;

    /* Map entire file - vmcore can be large, use sparse mapping in production */
    off_t size = lseek(fd, 0, SEEK_END);
    lseek(fd, 0, SEEK_SET);

    uint8_t *mem = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (mem == MAP_FAILED) {
        close(fd);
        return -1;
    }

    ctx->mem_map = mem;
    ctx->mem_size = size;
    ctx->base_addr = 0;  // Physical addresses
    ctx->fd = fd;
    return 0;
}

/* ============================================================================
 * Memory Read Abstraction
 * ==========================================================================*/

ssize_t hv_read_mem(hv_context_t *ctx, uint64_t addr, void *buf, size_t len) {
    if (!ctx) return -1;

    switch (ctx->backend) {
        case HV_BACKEND_PTRACE:
            return ptrace_read(ctx->pid, addr, buf, len);

        case HV_BACKEND_CORE:
            if (addr < ctx->base_addr || addr + len > ctx->base_addr + ctx->mem_size) {
                set_error(ctx, HV_ERR_BACKEND);
                return -1;
            }
            memcpy(buf, ctx->mem_map + (addr - ctx->base_addr), len);
            return len;

        case HV_BACKEND_VMCORE:
            if (ctx->vmcore) {
                return vmcore_read(ctx->vmcore, addr, buf, len);
            }
            set_error(ctx, HV_ERR_BACKEND);
            return -1;

        default:
            set_error(ctx, HV_ERR_BACKEND);
            return -1;
    }
}

/* ============================================================================
 * Symbol Resolution (DWARF + ELF)
 * ==========================================================================*/

/* External from dwarf.c */
uint64_t dw_resolve_symbol(dw_context_t *ctx, const char *name);

uint64_t hv_resolve_symbol(hv_context_t *ctx, const char *name) {
    if (!ctx || !ctx->dwctx) return 0;
    return dw_resolve_symbol(ctx->dwctx, name);
}

/* ============================================================================
 * Find libc/vmlinux path for DWARF
 * ==========================================================================*/

static const char *find_libc_path(pid_t pid) {
    char maps_path[64];
    snprintf(maps_path, sizeof(maps_path), "/proc/%d/maps", pid);
    FILE *f = fopen(maps_path, "r");
    if (!f) return NULL;

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "libc-") || strstr(line, "libc.so")) {
            char *path_start = strchr(line, '/');
            if (path_start) {
                char *path_end = strchr(path_start, '\n');
                if (path_end) *path_end = '\0';
                char *result = strdup(path_start);
                fclose(f);
                return result;
            }
        }
    }
    fclose(f);
    return NULL;
}

static const char *find_vmlinux_path(void) {
    static const char *paths[] = {
        "/usr/lib/debug/boot/vmlinux-%s",
        "/boot/vmlinux-%s",
        "/usr/lib/debug/lib/modules/%s/vmlinux",
        NULL
    };
    char kernel_release[256];
    FILE *f = fopen("/proc/sys/kernel/osrelease", "r");
    if (f) {
        fgets(kernel_release, sizeof(kernel_release), f);
        fclose(f);
        kernel_release[strcspn(kernel_release, "\n")] = '\0';
    } else {
        return NULL;
    }

    for (int i = 0; paths[i]; i++) {
        char path[512];
        snprintf(path, sizeof(path), paths[i], kernel_release);
        if (access(path, R_OK) == 0) return strdup(path);
    }
    return NULL;
}

/* ============================================================================
 * Initialize DWARF and Allocator Layout
 * ==========================================================================*/

static int init_allocator_layout(hv_context_t *ctx) {
    const char *binary_path = NULL;
    const char *debug_path = NULL;

    switch (ctx->backend) {
        case HV_BACKEND_PTRACE:
            binary_path = find_libc_path(ctx->pid);
            break;
        case HV_BACKEND_CORE:
            /* For coredump, binary path is in the ELF */
            binary_path = "/lib/x86_64-linux-gnu/libc.so.6";  // Fallback
            break;
        case HV_BACKEND_VMCORE:
            binary_path = find_vmlinux_path();
            break;
    }

    if (!binary_path) {
        set_error(ctx, HV_ERR_NOSYM);
        return -1;
    }

    ctx->dwctx = dw_open(binary_path, debug_path);
    if (!ctx->dwctx) {
        free((void*)binary_path);
        set_error(ctx, HV_ERR_NOSYM);
        return -1;
    }

    free((void*)binary_path);

    switch (ctx->allocator) {
        case HV_ALLOC_GLIBC:
            ctx->allocator_data = dw_resolve_glibc(ctx->dwctx);
            break;
        case HV_ALLOC_SLAB:
            ctx->allocator_data = dw_resolve_slab(ctx->dwctx);
            break;
        case HV_ALLOC_JEMALLOC:
            ctx->allocator_data = dw_resolve_jemalloc(ctx->dwctx);
            break;
    }

    if (!ctx->allocator_data) {
        set_error(ctx, HV_ERR_PARSE);
        return -1;
    }

    return 0;
}

/* ============================================================================
 * Context Creation
 * ==========================================================================*/

hv_context_t *hv_open_pid(pid_t pid, hv_allocator_t allocator) {
    hv_context_t *ctx = calloc(1, sizeof(hv_context_t));
    if (!ctx) return NULL;

    ctx->allocator = allocator;
    ctx->backend = HV_BACKEND_PTRACE;
    ctx->pid = pid;

    if (ptrace_attach(pid) != 0) {
        set_error(ctx, HV_ERR_PERM);
        free(ctx);
        return NULL;
    }

    if (init_allocator_layout(ctx) != 0) {
        hv_close(ctx);
        return NULL;
    }

    return ctx;
}

hv_context_t *hv_open_core(const char *path, hv_allocator_t allocator) {
    hv_context_t *ctx = calloc(1, sizeof(hv_context_t));
    if (!ctx) return NULL;

    ctx->allocator = allocator;
    ctx->backend = HV_BACKEND_CORE;

    if (core_load(path, ctx) != 0) {
        set_error(ctx, HV_ERR_BACKEND);
        free(ctx);
        return NULL;
    }

    if (init_allocator_layout(ctx) != 0) {
        hv_close(ctx);
        return NULL;
    }

    return ctx;
}

hv_context_t *hv_open_vmcore(const char *path, const char *vmlinux_path) {
    hv_context_t *ctx = calloc(1, sizeof(hv_context_t));
    if (!ctx) return NULL;

    ctx->allocator = HV_ALLOC_SLAB;
    ctx->backend = HV_BACKEND_VMCORE;

    ctx->vmcore = vmcore_open(path);
    if (!ctx->vmcore) {
        set_error(ctx, HV_ERR_BACKEND);
        free(ctx);
        return NULL;
    }

    const char *binary_path = vmlinux_path ? vmlinux_path : find_vmlinux_path();
    if (binary_path) {
        ctx->dwctx = dw_open(binary_path, NULL);
        if (ctx->dwctx) {
            ctx->allocator_data = dw_resolve_slab(ctx->dwctx);
        }
        if (!vmlinux_path) free((void*)binary_path);
    }

    if (!ctx->allocator_data) {
        set_error(ctx, HV_ERR_PARSE);
        hv_close(ctx);
        return NULL;
    }

    return ctx;
}

void hv_close(hv_context_t *ctx) {
    if (!ctx) return;

    if (ctx->backend == HV_BACKEND_PTRACE && ctx->pid > 0) {
        ptrace_detach(ctx->pid);
    }
    if (ctx->mem_map && ctx->mem_map != MAP_FAILED) {
        munmap(ctx->mem_map, ctx->mem_size);
    }
    if (ctx->fd >= 0) close(ctx->fd);
    if (ctx->vmcore) vmcore_close(ctx->vmcore);
    if (ctx->dwctx) dw_close(ctx->dwctx);
    free(ctx->allocator_data);
    free(ctx);
}

/* ============================================================================
 * Version
 * ==========================================================================*/

const char *hv_version(void) {
    return "0.1.0";
}

int hv_api_version(void) {
    return 10000;  // 1.0.0
}

/* ============================================================================
 * DWARF Context Accessor (for allocator backends)
 * ==========================================================================*/

void *hv_dwctx_get(hv_context_t *ctx) {
    return ctx ? ctx->dwctx : NULL;
}