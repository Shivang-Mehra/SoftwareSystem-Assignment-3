#ifndef FREELIST_H
#define FREELIST_H
#include <stddef.h>
#include <stdint.h>
#include "allocator.h"  

typedef struct common_header {
    int size;
    struct common_header *next;
} common_header_t;

#define HEADER_SIZE sizeof(common_header_t)


#if ALLOC_DEBUG
#define BLOCK_ALLOCATED ((common_header_t *)(uintptr_t)0xA110CA7ED0C0FFEEULL)
#define POISON_BYTE     0xDD
#else
#define BLOCK_ALLOCATED NULL
#endif
#define freelist_block_end(b) ((void *)((char *)(b) + HEADER_SIZE + (b)->size))

typedef struct {
    
    char *base;               
    size_t size;              
    size_t max_total;        
    common_header_t *head;    
} zone_t;

void freelist_init(zone_t *zone, void *memory, size_t total_bytes);
common_header_t *freelist_head(const zone_t *zone);
common_header_t *freelist_find_first_fit(zone_t *zone, size_t bytes_wanted, common_header_t **block_before);
common_header_t *freelist_find_best_fit(zone_t *zone, size_t bytes_wanted, common_header_t **block_before);
void freelist_add_in_order(zone_t *zone, common_header_t *block, common_header_t **block_before);
void *freelist_split_block(zone_t *zone, common_header_t *block_before, common_header_t *block, size_t bytes_wanted);
void freelist_add_to_front(zone_t *zone, common_header_t *block);
size_t freelist_total_free(const zone_t *zone);
void freelist_print(const zone_t *zone);
void freelist_count(const zone_t *zone, size_t *nodes, size_t *total, size_t *largest);

#endif