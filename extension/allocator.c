#include <sys/mman.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "allocator.h"
#include "freelist.h"
#include "slab.h"

#define TINY_MAX_TOTAL    256u              /* largest header + payload each zone serves */
#define SMALL_MAX_TOTAL   (8u * 1024)
#define MEDIUM_MAX_TOTAL  (32u * 1024)

static zone_t zones[ZONE_COUNT] = {
    [ZONE_TINY]   = { NULL, TINY_ZONE_SIZE,   TINY_MAX_TOTAL,   NULL },
    [ZONE_SMALL]  = { NULL, SMALL_ZONE_SIZE,  SMALL_MAX_TOTAL,  NULL },
    [ZONE_MEDIUM] = { NULL, MEDIUM_ZONE_SIZE, MEDIUM_MAX_TOTAL, NULL },
};

static const char *zone_names[ZONE_COUNT] = { "TINY", "SMALL", "MEDIUM" };

/* ---- Debugging support (Task 6): compiled in only with -DALLOC_DEBUG=1 ---- */

#if ALLOC_DEBUG

static size_t error_count;

static void report_error(const char *what, const void *ptr)
{
    error_count++;
    fprintf(stderr, "allocator: %s (%p)\n", what, ptr);
}

static void poison(void *start, size_t bytes)
{
    memset(start, POISON_BYTE, bytes);
}

/* True if every byte in the range is the poison value. Checks 8 bytes at a time, then the tail. */
static int is_poisoned(const void *start, size_t bytes)
{
    const unsigned char *p = (const unsigned char *)start;
    const uint64_t pattern = (uint64_t)POISON_BYTE * 0x0101010101010101ULL;

    while (bytes >= sizeof pattern) {
        uint64_t word;
        memcpy(&word, p, sizeof word);
        if (word != pattern) {
            return 0;
        }
        p += sizeof word;
        bytes -= sizeof word;
    }
    while (bytes > 0) {
        if (*p != POISON_BYTE) {
            return 0;
        }
        p++;
        bytes--;
    }
    return 1;
}

#define DBG_ERROR(what, ptr) report_error((what), (ptr))

#else

#define DBG_ERROR(what, ptr) ((void)0)

#endif

static void *get_mem_block(void *addr, size_t mem_size)
{
    void *block = mmap(addr, mem_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (block == MAP_FAILED) {
        return NULL;
    }
    return block;
}

static void merge(common_header_t *block_before, common_header_t *block)
{
    // if next free block starts where 'block' ends, then swallow it: size grows by header + its bytes.
    if (block->next != NULL && freelist_block_end(block) == (void *)block->next) {
        common_header_t *absorbed = block->next;
        block->size += (int)(HEADER_SIZE + absorbed->size);
        block->next = absorbed->next;
#if ALLOC_DEBUG
        poison(absorbed, HEADER_SIZE);      /* its header is now just free bytes inside 'block' */
#endif
    }

    // if 'block' start exactly where the previous free block ends then previous block swallows 'block'.
    if (block_before != NULL && freelist_block_end(block_before) == (void *)block) {
        block_before->size += (int)(HEADER_SIZE + block->size);
        block_before->next = block->next;
#if ALLOC_DEBUG
        poison(block, HEADER_SIZE);
#endif
    }
}

/* Smallest zone that can hold a request of num_bytes (header counted); ZONE_COUNT if none. */
static zone_id_t zone_for_size(size_t num_bytes)
{
    if (num_bytes == 0 || num_bytes > SIZE_MAX - HEADER_SIZE) {
        return ZONE_COUNT;
    }
    size_t total = num_bytes + HEADER_SIZE;
    for (int z = 0; z < ZONE_COUNT; z++) {
        if (total <= zones[z].max_total) {
            return (zone_id_t)z;
        }
    }
    return ZONE_COUNT;
}

/* Map zone z the first time it is needed. Keyed on base, not on the list being empty. */
static int zone_ensure_created(zone_id_t z)
{
    if (zones[z].base != NULL) {
        return 1;
    }
    void *mem = get_mem_block(NULL, zones[z].size);
    if (mem == NULL) {
        return 0;
    }
    zones[z].base = (char *)mem;
#if USE_SLAB
    if (z == ZONE_TINY) {
        slab_init(mem, zones[z].size);
        return 1;
    }
#endif
    freelist_init(&zones[z], mem, zones[z].size);
#if ALLOC_DEBUG
    poison((char *)mem + HEADER_SIZE, zones[z].size - HEADER_SIZE);   /* free memory is kept poisoned */
#endif
    return 1;
}

/* Which arena contains this address? ZONE_COUNT if none. */
static zone_id_t zone_for_pointer(const void *ptr)
{
    uintptr_t p = (uintptr_t)ptr;
    for (int z = 0; z < ZONE_COUNT; z++) {
        if (zones[z].base == NULL) {
            continue;
        }
        uintptr_t start = (uintptr_t)zones[z].base;
        if (p >= start && p < start + zones[z].size) {
            return (zone_id_t)z;
        }
    }
    return ZONE_COUNT;
}

/* Free-list figures for one zone; the slab-backed TINY zone reports its own (see slab_stats). */
static void zone_free_stats(zone_id_t z, size_t *nodes, size_t *free_bytes, size_t *largest)
{
#if USE_SLAB
    if (z == ZONE_TINY) {
        slab_stats(nodes, free_bytes, largest);
        return;
    }
#endif
    freelist_count(&zones[z], nodes, free_bytes, largest);
}

void *smalloc(size_t num_bytes)
{
    if (num_bytes == 0 || num_bytes > INT_MAX) {
        return NULL;
    }

    zone_id_t first = zone_for_size(num_bytes);
    if (first == ZONE_COUNT) {
        return NULL;
    }

    /* Try the right zone first, then escalate to larger zones if it cannot serve the request. */
    for (int z = first; z < ZONE_COUNT; z++) {
        if (!zone_ensure_created((zone_id_t)z)) {
            continue;
        }
#if USE_SLAB
        if (z == ZONE_TINY) {
            void *chunk = slab_alloc(num_bytes);
            if (chunk != NULL) {
                return chunk;
            }
            continue;
        }
#endif
        common_header_t *block_before = NULL;
#if USE_BEST_FIT
        common_header_t *block = freelist_find_best_fit(&zones[z], num_bytes, &block_before);
#else
        common_header_t *block = freelist_find_first_fit(&zones[z], num_bytes, &block_before);
#endif
        if (block != NULL) {
            void *ptr = freelist_split_block(&zones[z], block_before, block, num_bytes);
#if ALLOC_DEBUG
            if (!is_poisoned(ptr, num_bytes)) {
                report_error("write to freed memory detected in the block being allocated", ptr);
            }
#endif
            return ptr;
        }
    }
    return NULL;
}

void sfree(void *mem_ptr)
{
    if (mem_ptr == NULL) {
        return;
    }

    zone_id_t z = zone_for_pointer(mem_ptr);
    if (z == ZONE_COUNT) {
        DBG_ERROR("sfree: pointer was not allocated by this allocator", mem_ptr);
        return;                                  /* not one of ours: ignore */
    }

#if USE_SLAB
    if (z == ZONE_TINY) {
        slab_status_t status = slab_free(mem_ptr);
        if (status == SLAB_DOUBLE_FREE) {
            DBG_ERROR("sfree: double free", mem_ptr);
        } else if (status == SLAB_BAD_POINTER) {
            DBG_ERROR("sfree: invalid pointer (not the start of an allocation)", mem_ptr);
        }
        return;
    }
#endif

    common_header_t *header = (common_header_t *)((char *)mem_ptr - HEADER_SIZE);
    if ((char *)header < zones[z].base) {
        DBG_ERROR("sfree: invalid pointer (no room for a header before it)", mem_ptr);
        return;
    }

#if ALLOC_DEBUG
    if (header->next != BLOCK_ALLOCATED) {
        report_error("sfree: double free or invalid pointer (block is not marked allocated)", mem_ptr);
        return;                                  /* inserting it would corrupt the free list */
    }
    if (header->size <= 0 || (char *)freelist_block_end(header) > zones[z].base + zones[z].size) {
        report_error("sfree: invalid pointer (block size is impossible)", mem_ptr);
        return;
    }
    poison(mem_ptr, (size_t)header->size);       /* freed memory is filled so stale reads and writes show up */
#endif

    common_header_t *block_before = NULL;
    freelist_add_in_order(&zones[z], header, &block_before);
#if USE_MERGE
    merge(block_before, header);
#endif
}

void allocator_list_dump(void)
{
    for (int z = 0; z < ZONE_COUNT; z++) {
        printf("%s: ", zone_names[z]);
#if USE_SLAB
        if (z == ZONE_TINY) {
            size_t units, free_bytes, largest;
            slab_stats(&units, &free_bytes, &largest);
            printf("slab, %zu bytes free in %zu pages with room\n", free_bytes, units);
            continue;
        }
#endif
        freelist_print(&zones[z]);
    }
}

size_t allocator_free_mem_size(void)
{
    size_t total = 0;
    for (int z = 0; z < ZONE_COUNT; z++) {
        if (zones[z].base == NULL) {
            total += zones[z].size - HEADER_SIZE;
            continue;
        }
        size_t n, f, l;
        zone_free_stats((zone_id_t)z, &n, &f, &l);
        total += f;
    }
    return total;
}

size_t allocator_req_mem(size_t payload_size)
{
    return payload_size + HEADER_SIZE;
}

void allocator_zone_stats(zone_id_t zone, size_t *nodes, size_t *free_bytes, size_t *largest)
{
    zone_free_stats(zone, nodes, free_bytes, largest);
}

size_t allocator_zone_size(zone_id_t zone)
{
    return zones[zone].size;
}

void allocator_stats(size_t *nodes, size_t *free_bytes, size_t *largest)
{
    *nodes = *free_bytes = *largest = 0;
    for (int z = 0; z < ZONE_COUNT; z++) {
        size_t n, f, l;
        zone_free_stats((zone_id_t)z, &n, &f, &l);
        *nodes += n;
        *free_bytes += f;
        if (l > *largest) {
            *largest = l;
        }
    }
}

/* ---- Heap checking and leak report (Task 6) ---- */

#if ALLOC_DEBUG

size_t allocator_error_count(void)
{
    return error_count;
}

/* Walk the blocks of a list-based zone from its first header to its end. */
static size_t check_list_zone(zone_id_t z)
{
    zone_t *zone = &zones[z];
    char *end = zone->base + zone->size;
    char *p = zone->base;
    size_t problems = 0, free_blocks = 0;

    while (p < end) {
        common_header_t *h = (common_header_t *)p;
        if (p + HEADER_SIZE > end || h->size < 0 || p + HEADER_SIZE + h->size > end) {
            printf("  %s: corrupt block header at %p\n", zone_names[z], (void *)p);
            return problems + 1;
        }
        if (h->next != BLOCK_ALLOCATED) {
            free_blocks++;
            if (!is_poisoned(h + 1, (size_t)h->size)) {
                printf("  %s: free block at %p (size %d) was written to after being freed\n",
                       zone_names[z], (void *)h, h->size);
                problems++;
            }
        }
        p += HEADER_SIZE + h->size;
    }

    size_t nodes, free_bytes, largest;
    freelist_count(zone, &nodes, &free_bytes, &largest);
    if (nodes != free_blocks) {
        printf("  %s: free list has %zu blocks but the heap holds %zu free blocks\n",
               zone_names[z], nodes, free_blocks);
        problems++;
    }
    return problems;
}

size_t allocator_check_heap(void)
{
    size_t problems = 0;
    for (int z = 0; z < ZONE_COUNT; z++) {
        if (zones[z].base == NULL) {
            continue;
        }
#if USE_SLAB
        if (z == ZONE_TINY) {
            problems += slab_check();
            continue;
        }
#endif
        problems += check_list_zone((zone_id_t)z);
    }
    return problems;
}

size_t allocator_report_leaks(void)
{
    size_t total = 0;
    printf("Leak report:\n");
    for (int z = 0; z < ZONE_COUNT; z++) {
        if (zones[z].base == NULL) {
            continue;
        }
#if USE_SLAB
        if (z == ZONE_TINY) {
            total += slab_report_leaks(10);
            continue;
        }
#endif
        char *end = zones[z].base + zones[z].size;
        size_t zone_leaks = 0, zone_bytes = 0;
        for (char *p = zones[z].base; p + HEADER_SIZE <= end; ) {
            common_header_t *h = (common_header_t *)p;
            if (h->size < 0 || p + HEADER_SIZE + h->size > end) {
                printf("  %s: heap is corrupt at %p, walk stopped\n", zone_names[z], (void *)p);
                break;
            }
            if (h->next == BLOCK_ALLOCATED) {
                if (zone_leaks < 10) {
                    printf("  %s: leaked %d bytes at %p\n", zone_names[z], h->size, (void *)(h + 1));
                }
                zone_leaks++;
                zone_bytes += (size_t)h->size;
            }
            p += HEADER_SIZE + h->size;
        }
        if (zone_leaks > 10) {
            printf("  %s: ... and %zu more\n", zone_names[z], zone_leaks - 10);
        }
        if (zone_leaks > 0) {
            printf("  %s: %zu blocks, %zu bytes still allocated\n", zone_names[z], zone_leaks, zone_bytes);
        }
        total += zone_leaks;
    }
    printf("  total: %zu blocks still allocated\n", total);
    return total;
}

#else

size_t allocator_error_count(void)
{
    return 0;
}

size_t allocator_check_heap(void)
{
    return 0;
}

size_t allocator_report_leaks(void)
{
    fprintf(stderr, "allocator_report_leaks: build with -DALLOC_DEBUG=1 to enable the leak report\n");
    return 0;
}

#endif
