/* Tests for the TINY slab (build with -DUSE_SLAB=1; ALLOC_DEBUG is optional). */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include "allocator.h"

#if !USE_SLAB
#error "slab_test.c needs -DUSE_SLAB=1"
#endif

static int failures;

#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS: %s\n", msg); } \
    else      { printf("FAIL: %s  (line %d)\n", msg, __LINE__); failures++; } \
} while (0)

#define PAGES (allocator_zone_size(ZONE_TINY) / 4096)

/* Allocate size-byte requests until TINY is full (the next one would escalate to SMALL). Returns how many. */
static size_t fill_tiny(size_t size, void **out, size_t max)
{
    size_t n = 0;
    while (n < max) {
        size_t nodes, before, after, largest;
        allocator_zone_stats(ZONE_TINY, &nodes, &before, &largest);
        void *p = smalloc(size);
        allocator_zone_stats(ZONE_TINY, &nodes, &after, &largest);
        if (p == NULL || after >= before) {      /* TINY could not serve it: p came from SMALL or is NULL */
            if (p != NULL) {
                sfree(p);
            }
            break;
        }
        out[n++] = p;
    }
    return n;
}

int main(void)
{
    static void *ptrs[300000];

    /* 0. statistics must work before the zone has been created (regression: this once looped forever) */
    size_t n0, f0, l0;
    allocator_zone_stats(ZONE_TINY, &n0, &f0, &l0);
    CHECK(n0 == 0 && f0 == 0 && l0 == 0, "TINY statistics are zero before the zone exists");

    /* 1. alignment and distinctness for every request size TINY serves */
    int aligned = 1, distinct = 1;
    void *seen[240];
    for (size_t s = 1; s <= 240; s++) {
        seen[s - 1] = smalloc(s);
        if (((uintptr_t)seen[s - 1] & 15u) != 0) {
            aligned = 0;
        }
        for (size_t t = 0; t + 1 < s; t++) {
            if (seen[t] == seen[s - 1]) {
                distinct = 0;
            }
        }
    }
    CHECK(aligned, "every chunk is 16-byte aligned");
    CHECK(distinct, "no two live chunks share an address");
    for (size_t s = 1; s <= 240; s++) {
        sfree(seen[s - 1]);
    }

    /* 2. 241 bytes (256 with a header) belongs to SMALL, not the slab */
    void *p = smalloc(241);
    size_t nodes, free_before, largest;
    allocator_zone_stats(ZONE_TINY, &nodes, &free_before, &largest);
    CHECK(free_before == allocator_zone_size(ZONE_TINY), "a 241-byte request does not touch the slab");
    sfree(p);

    /* 3. capacity: 16-byte chunks, 256 per page */
    size_t n16 = fill_tiny(16, ptrs, 300000);
    CHECK(n16 == PAGES * 256, "16-byte requests fill every page with 256 chunks");

    /* 4. empty pages return to the pool and can serve another size class */
    for (size_t i = 0; i < n16; i++) {
        sfree(ptrs[i]);
    }
    allocator_zone_stats(ZONE_TINY, &nodes, &free_before, &largest);
    CHECK(free_before == allocator_zone_size(ZONE_TINY), "after freeing everything all pages are back in the pool");
    size_t n240 = fill_tiny(240, ptrs, 300000);
    CHECK(n240 == PAGES * 17, "the same pages now hold 17 chunks of 240 bytes each");
    for (size_t i = 0; i < n240; i++) {
        sfree(ptrs[i]);
    }

    /* 5. a page that still holds one live chunk is not released */
    void *keep = smalloc(64);
    void *tmp[100];
    for (int i = 0; i < 100; i++) {
        tmp[i] = smalloc(64);
    }
    for (int i = 0; i < 100; i++) {
        sfree(tmp[i]);
    }
    allocator_zone_stats(ZONE_TINY, &nodes, &free_before, &largest);
    CHECK(free_before == allocator_zone_size(ZONE_TINY) - 4096 + 63 * 64,
          "a page with a live chunk stays assigned to its class; the empty page is released");
    sfree(keep);
    allocator_zone_stats(ZONE_TINY, &nodes, &free_before, &largest);
    CHECK(free_before == allocator_zone_size(ZONE_TINY), "freeing the last chunk releases the page");

    /* 6. reuse: a freed chunk is the next one handed out for its class */
    void *a = smalloc(100), *b = smalloc(100);
    sfree(a);
    void *c = smalloc(100);
    CHECK(c == a, "a freed chunk is reused first");
    sfree(b);
    sfree(c);

    /* 7. escalation: once TINY is full, small requests are served from SMALL */
    size_t n = fill_tiny(100, ptrs, 300000);
    void *spill = smalloc(100);
    CHECK(spill != NULL, "a 100-byte request still succeeds when TINY is full (served by SMALL)");
    size_t small_nodes, small_free, small_largest;
    allocator_zone_stats(ZONE_SMALL, &small_nodes, &small_free, &small_largest);
    CHECK(small_free < allocator_zone_size(ZONE_SMALL), "... and it came out of the SMALL zone");
    sfree(spill);
    for (size_t i = 0; i < n; i++) {
        sfree(ptrs[i]);
    }
    allocator_zone_stats(ZONE_TINY, &nodes, &free_before, &largest);
    CHECK(free_before == allocator_zone_size(ZONE_TINY), "TINY is fully free again");
    CHECK(allocator_check_heap() == 0, "heap check is clean");

    printf("\n%s (%d failures)\n", failures ? "SOME TESTS FAILED" : "ALL TESTS PASSED", failures);
    return failures ? 1 : 0;
}