#ifndef ALLOCATOR_H
#define ALLOCATOR_H

#include <stddef.h>

#define MEM_SIZE 1024

void *smalloc(size_t num_bytes);
void sfree(void *mem_ptr);

#endif
