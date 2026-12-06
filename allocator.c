#include <sys/mman.h>
#include <limits.h>
#include "allocator.h"
#include "freelist.h"

static int memory_ready = 0;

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

void *smalloc(size_t num_bytes)
{
    if (num_bytes == 0 || num_bytes > INT_MAX) {
        return NULL;
        }

    
    if (!memory_ready) {
        void *memory = get_mem_block(NULL, MEM_SIZE);
        if (memory == NULL) {
            return NULL;
        }
        freelist_init(memory, MEM_SIZE);
        memory_ready = 1;
    }
    
    common_header_t *block_before = NULL;
    #if USE_BEST_FIT
        common_header_t *block = freelist_find_best_fit(num_bytes, &block_before);
    #else
        common_header_t *block = freelist_find_first_fit(num_bytes, &block_before);
    #endif
    if (block == NULL) {
        return NULL;
    }
    return freelist_split_block(block_before, block, num_bytes);
}

void sfree(void *mem_ptr)
{
    if (mem_ptr == NULL) {
        return;
    }

    common_header_t *header = (common_header_t *)((char *)mem_ptr - HEADER_SIZE);
    common_header_t *block_before = NULL;
    freelist_add_in_order(header, &block_before);
    #if USE_MERGE
        merge(block_before, header);
    #endif
}

void allocator_list_dump(void)
{
    freelist_print();
}

size_t allocator_free_mem_size(void)
{
    return freelist_total_free();
}

size_t allocator_req_mem(size_t payload_size)
{
    return payload_size + HEADER_SIZE;   
}

void allocator_stats(size_t *nodes, size_t *free_bytes, size_t *largest)
{
    freelist_count(nodes, free_bytes, largest);
}