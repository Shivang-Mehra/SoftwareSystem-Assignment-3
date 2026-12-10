#ifndef FREELIST_H
#define FREELIST_H
#include <stddef.h>

typedef struct common_header {
    int size;
    struct common_header *next;
} common_header_t;

#define HEADER_SIZE sizeof(common_header_t)
#define freelist_block_end(b) ((void *)((char *)(b) + HEADER_SIZE + (b)->size))

void freelist_init(void *memory, size_t total_bytes);
common_header_t *freelist_head(void);
common_header_t *freelist_find_first_fit(size_t bytes_wanted, common_header_t **block_before);
common_header_t *freelist_find_best_fit(size_t bytes_wanted, common_header_t **block_before);
void freelist_add_in_order(common_header_t *block, common_header_t **block_before);
void *freelist_split_block(common_header_t *block_before, common_header_t *block, size_t bytes_wanted);
void freelist_add_to_front(common_header_t *block);
size_t freelist_total_free(void);
void freelist_print(void);
void freelist_count(size_t *nodes, size_t *total, size_t *largest);

#endif