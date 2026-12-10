#ifndef ALLOCATOR_H
#define ALLOCATOR_H
#include <stddef.h>

#ifndef USE_BEST_FIT
#define USE_BEST_FIT 1
#endif

#ifndef USE_MERGE
#define USE_MERGE 1
#endif

#define MEM_SIZE (10 * 1024 * 1024)   /* single heap, same total as the three zones */

void *smalloc(size_t num_bytes);
void sfree(void *mem_ptr);
void allocator_list_dump(void);
size_t allocator_free_mem_size(void);
size_t allocator_req_mem(size_t payload_size);
void allocator_stats(size_t *nodes, size_t *free_bytes, size_t *largest);

#endif