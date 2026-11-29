#ifndef FREELIST_H
#define FREELIST_H

#include <stddef.h>

typedef struct __common_header_t {
    int size;                          
    struct __common_header_t *next;    
} common_header_t;

#define HEADER_SIZE (sizeof(common_header_t))


void freelist_init(void *memory, size_t total_bytes);
common_header_t *freelist_head(void);
common_header_t *freelist_find_first_fit(size_t bytes_wanted,common_header_t **block_before);
void *freelist_split_block(common_header_t *block_before, common_header_t *block, size_t bytes_wanted);
void freelist_add_to_front(common_header_t *block);

size_t freelist_total_free(void);
void freelist_print(void);

#endif
