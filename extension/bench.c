/* Benchmarks for the Task 6 extensions :) 
 *   ./bench capacity   how many small requests TINY serves before it is full (random sizes 1..240)
 *   ./bench churn      speed of alloc/free churn confined to TINY (live set of 2000 objects)
 *   ./bench mixed      speed of the Task 4/5 style workload (sizes up to 32 KB, 512 live blocks)
 * Prints one result line per run. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "allocator.h"

static double now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e9 + ts.tv_nsec;
}

static size_t tiny_free(void)
{
    size_t n, f, l;
    allocator_zone_stats(ZONE_TINY, &n, &f, &l);
    return f;
}

static void run_capacity(unsigned seed)
{
    srand(seed);
    sfree(smalloc(1));                                
    static void *ptrs[400000];
    size_t count = 0, payload = 0;
    for (;;) {
        size_t size = (size_t)(rand() % 240) + 1;
        size_t before = tiny_free();
        void *p = smalloc(size);
        if (p == NULL || tiny_free() >= before) {     
            if (p != NULL) {
                sfree(p);
            }
            break;
        }
        ptrs[count++] = p;
        payload += size;
    }
    printf("capacity allocations=%zu payload_bytes=%zu payload_share_of_TINY=%.4f\n",
           count, payload, (double)payload / (double)allocator_zone_size(ZONE_TINY));
    for (size_t i = 0; i < count; i++) {
        sfree(ptrs[i]);
    }
}

static void run_churn(unsigned seed)
{
    enum { LIVE = 2000, OPS = 2000000 };
    static void *pool[LIVE];
    memset(pool, 0, sizeof pool);
    srand(seed);

    double start = now_ns();
    size_t failures = 0;
    for (int i = 0; i < OPS; i++) {
        int slot = rand() % LIVE;
        if (pool[slot] != NULL) {
            sfree(pool[slot]);
            pool[slot] = NULL;
        } else {
            pool[slot] = smalloc((size_t)(rand() % 240) + 1);
            if (pool[slot] == NULL) {
                failures++;
            }
        }
    }
    double elapsed = now_ns() - start;

    size_t nodes, f, l;
    allocator_zone_stats(ZONE_TINY, &nodes, &f, &l);
    printf("churn ns_per_op=%.1f failures=%zu tiny_free_units=%zu tiny_free_bytes=%zu\n",
           elapsed / OPS, failures, nodes, f);
    for (int i = 0; i < LIVE; i++) {
        sfree(pool[i]);
    }
}

static void run_mixed(unsigned seed)
{
    enum { REQUESTS = 200000, LIVE = 512, D_FREQ = 128 };
    static void *pool[LIVE];
    memset(pool, 0, sizeof pool);
    srand(seed);

    double start = now_ns();
    size_t ok = 0, idx = 0;
    for (int i = 0; i < REQUESTS; i++) {
        size_t sz = (size_t)(rand() % (32 * 1024)) + 1;
        void *p = smalloc(sz);
        if (p != NULL) {
            ok++;
            if (pool[idx] != NULL) {
                sfree(pool[idx]);
            }
            pool[idx] = p;
            idx = (idx + 1) % LIVE;
        }
        if ((i + 1) % D_FREQ == 0) {
            int k = rand() % LIVE;
            if (pool[k] != NULL) {
                sfree(pool[k]);
                pool[k] = NULL;
            }
        }
    }
    double elapsed = now_ns() - start;
    printf("mixed ns_per_request=%.1f success_pct=%.2f\n", elapsed / REQUESTS, 100.0 * ok / REQUESTS);
    for (int i = 0; i < LIVE; i++) {
        sfree(pool[i]);
    }
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "churn";
    unsigned seed = argc > 2 ? (unsigned)atoi(argv[2]) : 1u;
    if (strcmp(mode, "capacity") == 0) {
        run_capacity(seed);
    } else if (strcmp(mode, "mixed") == 0) {
        run_mixed(seed);
    } else {
        run_churn(seed);
    }
    return 0;
}