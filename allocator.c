#include <sys/mman.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include "allocator.h"
#include "freelist.h"

#define TINY_MAX_TOTAL    256u              
#define SMALL_MAX_TOTAL   (8u * 1024)
#define MEDIUM_MAX_TOTAL  (32u * 1024)

static zone_t zones[ZONE_COUNT] = {
    [ZONE_TINY]   = { NULL, TINY_ZONE_SIZE,   TINY_MAX_TOTAL,   NULL },
    [ZONE_SMALL]  = { NULL, SMALL_ZONE_SIZE,  SMALL_MAX_TOTAL,  NULL },
    [ZONE_MEDIUM] = { NULL, MEDIUM_ZONE_SIZE, MEDIUM_MAX_TOTAL, NULL },
};

static const char *zone_names[ZONE_COUNT] = { "TINY", "SMALL", "MEDIUM" };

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
        block->size += (int)(HEADER_SIZE + block->next->size);
        block->next = block->next->next;
    }

    // if 'block' start exactly where the previous free block ends then previous block swallows 'block'.
    if (block_before != NULL && freelist_block_end(block_before) == (void *)block) {
        block_before->size += (int)(HEADER_SIZE + block->size);
        block_before->next = block->next;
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
    freelist_init(&zones[z], mem, zones[z].size);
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
        common_header_t *block_before = NULL;
#if USE_BEST_FIT
        common_header_t *block = freelist_find_best_fit(&zones[z], num_bytes, &block_before);
#else
        common_header_t *block = freelist_find_first_fit(&zones[z], num_bytes, &block_before);
#endif
        if (block != NULL) {
            return freelist_split_block(&zones[z], block_before, block, num_bytes);
        }
    }
    return NULL;
}

void sfree(void *mem_ptr)
{
    if (mem_ptr == NULL) {
        return;
    }

    common_header_t *header = (common_header_t *)((char *)mem_ptr - HEADER_SIZE);
    zone_id_t z = zone_for_pointer(header);
    if (z == ZONE_COUNT) {
        return;                     
    }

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
        freelist_print(&zones[z]);
    }
}

size_t allocator_free_mem_size(void)
{
    size_t total = 0;
    for (int z = 0; z < ZONE_COUNT; z++) {
        if (zones[z].base == NULL) {
            total += zones[z].size - HEADER_SIZE;  // not yet mapped, so its all free
        } else {
            total += freelist_total_free(&zones[z]);
        }
    }
    return total;
}

size_t allocator_req_mem(size_t payload_size)
{
    return payload_size + HEADER_SIZE;
}

void allocator_zone_stats(zone_id_t zone, size_t *nodes, size_t *free_bytes, size_t *largest)
{
    freelist_count(&zones[zone], nodes, free_bytes, largest);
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
        freelist_count(&zones[z], &n, &f, &l);
        *nodes += n;
        *free_bytes += f;
        if (l > *largest) {
            *largest = l;
        }
    }
}
