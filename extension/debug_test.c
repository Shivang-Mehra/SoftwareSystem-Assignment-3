/* Tests for the Task 6 extensions. Build with -DALLOC_DEBUG=1, with and without -DUSE_SLAB=1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "allocator.h"
#include "freelist.h"       

#if !ALLOC_DEBUG
#error "debug_test.c needs -DALLOC_DEBUG=1"
#endif

static int failures;

#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS: %s\n", msg); } \
    else      { printf("FAIL: %s  (line %d)\n", msg, __LINE__); failures++; } \
} while (0)

#define TINY_N    100       
#define SMALL_N   2000
#define MEDIUM_N  20000

static void test_leak_report(void)
{
    printf("\n-- leak report --\n");
    void *p[5];
    size_t sizes[5] = { 50, 1000, 10000, 70, 5000 };
    for (int i = 0; i < 5; i++) {
        p[i] = smalloc(sizes[i]);
    }
    sfree(p[1]);
    sfree(p[3]);
    size_t leaks = allocator_report_leaks();
    CHECK(leaks == 3, "report lists exactly the 3 blocks that were never freed");
    sfree(p[0]);
    sfree(p[2]);
    sfree(p[4]);
    CHECK(allocator_report_leaks() == 0, "report is empty once everything is freed");
}

static void test_double_free(void)
{
    printf("\n-- double free --\n");
    size_t sizes[3] = { TINY_N, SMALL_N, MEDIUM_N };
    const char *names[3] = { "TINY", "SMALL", "MEDIUM" };
    for (int i = 0; i < 3; i++) {
        void *a = smalloc(sizes[i]), *b = smalloc(sizes[i]), *c = smalloc(sizes[i]);
        sfree(b);
        size_t free_before = allocator_free_mem_size(), errs = allocator_error_count();
        sfree(b);
        char msg[96];
        snprintf(msg, sizeof msg, "%s: second free of an unmerged block is reported", names[i]);
        CHECK(allocator_error_count() == errs + 1, msg);
        snprintf(msg, sizeof msg, "%s: ... and the free list is left untouched", names[i]);
        CHECK(allocator_free_mem_size() == free_before, msg);
        sfree(a);
        sfree(c);

     
        errs = allocator_error_count();
        sfree(b);
        snprintf(msg, sizeof msg, "%s: second free of a merged block is reported", names[i]);
        CHECK(allocator_error_count() == errs + 1, msg);
    }
    CHECK(allocator_check_heap() == 0, "heap is still consistent after the double frees");
}

static void test_invalid_pointers(void)
{
    printf("\n-- invalid pointers --\n");
    size_t errs = allocator_error_count();
    int local = 0;
    sfree(&local);
    CHECK(allocator_error_count() == errs + 1, "pointer to a stack variable is reported");

    errs = allocator_error_count();
    sfree(NULL);
    CHECK(allocator_error_count() == errs, "freeing NULL is not an error");

    size_t sizes[3] = { TINY_N, SMALL_N, MEDIUM_N };
    const char *names[3] = { "TINY", "SMALL", "MEDIUM" };
    for (int i = 0; i < 3; i++) {
        char *p = smalloc(sizes[i]);
        memset(p, 0, sizes[i]);
        errs = allocator_error_count();
        sfree(p + 24);                       
        char msg[96];
        snprintf(msg, sizeof msg, "%s: pointer into the middle of a block is reported", names[i]);
        CHECK(allocator_error_count() == errs + 1, msg);
        sfree(p);
    }
    CHECK(allocator_check_heap() == 0, "heap is still consistent after the bad frees");
}

static void test_write_after_free(void)
{
    printf("\n-- write after free --\n");
    unsigned char *a = smalloc(TINY_N), *b = smalloc(TINY_N), *c = smalloc(TINY_N);
    sfree(a);
    sfree(b);
    CHECK(allocator_check_heap() == 0, "heap check is clean before the stray write");
#if USE_SLAB
    memset(b, 0xFF, 2);                     
#else
    a[40] = 'X';                             
#endif
    CHECK(allocator_check_heap() >= 1, "heap check finds the write to freed memory");
#if USE_SLAB
    memset(b, 0, 2);                         
#else
    a[40] = POISON_BYTE;
    CHECK(allocator_check_heap() == 0, "heap check is clean again once the byte is restored");
#endif
    sfree(c);
}

static void test_write_caught_on_allocation(void)
{
#if !USE_SLAB
    printf("\n-- write after free, caught when the block is reused --\n");
    unsigned char *p = smalloc(SMALL_N);
    unsigned char *guard = smalloc(SMALL_N);
    sfree(p);
    p[10] = 'X';
    size_t errs = allocator_error_count();
    unsigned char *q = smalloc(SMALL_N);    
    CHECK(q == p, "the freed hole is reused");
    CHECK(allocator_error_count() == errs + 1, "smalloc reports the stray write");
    sfree(q);
    sfree(guard);
#endif
}

static void test_random_workload(void)
{
    printf("\n-- random workload --\n");
    enum { LIVE = 600, OPS = 120000 };
    static void *pool[LIVE];
    srand(12345);
    size_t injected = 0, errs_before = allocator_error_count();

    for (int i = 0; i < OPS; i++) {
        int slot = rand() % LIVE;
        if (pool[slot] != NULL) {
            sfree(pool[slot]);
            if (rand() % 50 == 0) {
                sfree(pool[slot]);          
                injected++;
            }
            pool[slot] = NULL;
        } else {
            int r = rand() % 10;
            size_t n = (r < 4) ? (size_t)(rand() % 240) + 1
                     : (r < 7) ? (size_t)(rand() % 7000) + 241
                               : (size_t)(rand() % 24000) + 8200;
            pool[slot] = smalloc(n);
            if (pool[slot] != NULL) {
                memset(pool[slot], 0xA5, n);     
            }
        }
        if (i % 20000 == 0 && allocator_check_heap() != 0) {
            printf("FAIL: heap check failed at operation %d\n", i);
            failures++;
        }
    }
    CHECK(allocator_error_count() - errs_before == injected, "every injected double free was reported, and nothing else was");
    CHECK(allocator_check_heap() == 0, "heap is consistent after the workload");

    for (int i = 0; i < LIVE; i++) {
        sfree(pool[i]);
    }
    CHECK(allocator_check_heap() == 0, "heap is consistent after freeing everything");
    CHECK(allocator_report_leaks() == 0, "no leaks after freeing everything");

    size_t nodes, free_bytes, largest;
    allocator_zone_stats(ZONE_SMALL, &nodes, &free_bytes, &largest);
    CHECK(nodes == 1, "SMALL is back to a single free block");
    allocator_zone_stats(ZONE_MEDIUM, &nodes, &free_bytes, &largest);
    CHECK(nodes == 1, "MEDIUM is back to a single free block");
#if !USE_SLAB
    allocator_zone_stats(ZONE_TINY, &nodes, &free_bytes, &largest);
    CHECK(nodes == 1, "TINY is back to a single free block");
#else
    allocator_zone_stats(ZONE_TINY, &nodes, &free_bytes, &largest);
    CHECK(free_bytes == allocator_zone_size(ZONE_TINY), "every TINY page is back in the pool");
#endif
}

int main(void)
{
    test_leak_report();
    test_double_free();
    test_invalid_pointers();
    test_write_after_free();
    test_write_caught_on_allocation();
    test_random_workload();

    printf("\n%s (%d failures)\n", failures ? "SOME TESTS FAILED" : "ALL TESTS PASSED", failures);
    return failures ? 1 : 0;
}