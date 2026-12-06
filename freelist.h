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

// Like find_first_fit, but returns SMALLEST free block thats big
common_header_t *freelist_find_best_fit(size_t bytes_wanted, common_header_t **block_before);

// Address just after the end of a block. If another block starts exactly there, the two blocks are neighbours
static inline void *freelist_block_end(const common_header_t *block)
{
    return (char *)block + HEADER_SIZE + block->size;
}

void freelist_add_in_order(common_header_t *block, common_header_t **block_before);

void freelist_add_to_front(common_header_t *block);

size_t freelist_total_free(void);
void freelist_print(void);
void freelist_count(size_t *nodes, size_t *total, size_t *largest);
