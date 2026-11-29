/* ============================================================================
 * Test Heap States - Known configurations for unit testing
 * ============================================================================

 * Compiles to test binaries with deterministic heap layouts.
 * Run under heapviz to verify parser correctness.
*/

#define _GNU_SOURCE
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <malloc.h>

/* ============================================================================
 * Test 1: Basic glibc arena state
 * ============================================================================/

void test_basic_arena(void) {
    /* Allocate known sizes to populate specific bins */
    void *a = malloc(32);    // fastbin (0x20)
    void *b = malloc(64);    // fastbin (0x40)
    void *c = malloc(128);   // fastbin (0x80)
    void *d = malloc(256);   // smallbin
    void *e = malloc(512);   // smallbin
    void *f = malloc(1024);  // smallbin
    void *g = malloc(2048);  // largebin
    void *h = malloc(4096);  // largebin

    /* Free in specific order to create known freelist */
    free(b);  // fastbin 0x40
    free(d);  // smallbin
    free(f);  // smallbin

    /* Allocate large, then free to unsorted bin */
    void *large = malloc(8192);
    free(large);  // unsorted bin

    /* tcache fills from fastbins */
    for (int i = 0; i < 7; i++) {
        void *t = malloc(32);
        free(t);
    }

    fprintf(stderr, "PID: %d\n", getpid());
    fprintf(stderr, "Test: basic_arena\n");
    fprintf(stderr, "Expected:\n");
    fprintf(stderr, "  fastbin[0x20]: 7 entries (tcache)\n");
    fprintf(stderr, "  fastbin[0x40]: 1 entry\n");
    fprintf(stderr, "  unsorted: 1 entry (8192)\n");
    fprintf(stderr, "  smallbin[256]: 1 entry\n");
    fprintf(stderr, "  smallbin[1024]: 1 entry\n");
    fprintf(stderr, "  largebin[2048]: 1 entry\n");
    fprintf(stderr, "  largebin[4096]: 1 entry\n");

    sleep(300);  // Keep alive for inspection
}

/* ============================================================================
 * Test 2: Thread arena creation
 * ============================================================================/

#include <pthread.h>

void *thread_alloc(void *arg) {
    for (int i = 0; i < 100; i++) {
        void *p = malloc(64);
        free(p);
    }
    return NULL;
}

void test_thread_arenas(void) {
    pthread_t threads[4];
    for (int i = 0; i < 4; i++) {
        pthread_create(&threads[i], NULL, thread_alloc, NULL);
    }
    for (int i = 0; i < 4; i++) {
        pthread_join(threads[i], NULL);
    }

    fprintf(stderr, "PID: %d\n", getpid());
    fprintf(stderr, "Test: thread_arenas (4 threads)\n");
    fprintf(stderr, "Expected: 1 main arena + 4 thread arenas\n");

    sleep(300);
}

/* ============================================================================
 * Test 3: Mmap regions
 * ============================================================================/

void test_mmap_regions(void) {
    void *m1 = mmap(NULL, 4096, PROT_READ|PROT_WRITE,
                    MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    void *m2 = mmap(NULL, 65536, PROT_READ|PROT_WRITE,
                    MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    void *m3 = malloc(200000);  // Large allocation -> mmap

    fprintf(stderr, "PID: %d\n", getpid());
    fprintf(stderr, "Test: mmap_regions\n");
    fprintf(stderr, "Expected: 3 mmap regions (4K, 64K, ~200K)\n");

    sleep(300);
}

/* ============================================================================
 * Test 4: Heap corruption patterns (for detection)
 * ============================================================================/

void test_heap_corruption(void) {
    void *a = malloc(64);
    void *b = malloc(64);
    void *c = malloc(64);

    /* Overflow a into b's metadata */
    memset(a, 0x41, 80);  // Overwrite b's size field

    /* Use-after-free */
    free(b);
    memset(b, 0x42, 64);  // Write to freed chunk

    /* Double free */
    free(c);
    free(c);

    fprintf(stderr, "PID: %d\n", getpid());
    fprintf(stderr, "Test: heap_corruption\n");
    fprintf(stderr, "Expected: corrupted chunk headers, double free in tcache\n");

    sleep(300);
}

/* ============================================================================
 * Test 5: Jemalloc arena (if linked with jemalloc)
 * ============================================================================/

void test_jemalloc(void) {
    /* Requires linking with -ljemalloc */
    void *a = malloc(32);
    void *b = malloc(64);
    void *c = malloc(128);
    free(b);
    free(c);

    fprintf(stderr, "PID: %d\n", getpid());
    fprintf(stderr, "Test: jemalloc\n");

    sleep(300);
}

/* ============================================================================
 * Main
 * ============================================================================/

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <test_name>\n", argv[0]);
        fprintf(stderr, "Tests: basic_arena, thread_arenas, mmap_regions, heap_corruption\n");
        return 1;
    }

    mallopt(M_TRIM_THRESHOLD, -1);  // Don't trim top chunk
    mallopt(M_MMAP_THRESHOLD, 128*1024);  // mmap threshold

    if (strcmp(argv[1], "basic_arena") == 0) test_basic_arena();
    else if (strcmp(argv[1], "thread_arenas") == 0) test_thread_arenas();
    else if (strcmp(argv[1], "mmap_regions") == 0) test_mmap_regions();
    else if (strcmp(argv[1], "heap_corruption") == 0) test_heap_corruption();
    else if (strcmp(argv[1], "jemalloc") == 0) test_jemalloc();
    else {
        fprintf(stderr, "Unknown test: %s\n", argv[1]);
        return 1;
    }

    return 0;
}