#ifndef SLAB_H
#define SLAB_H
#include <stddef.h>
#define SLAB_MAX_PAYLOAD 240u   

typedef enum { SLAB_OK, SLAB_BAD_POINTER, SLAB_DOUBLE_FREE } slab_status_t;

void slab_init(void *memory, size_t bytes);
void *slab_alloc(size_t bytes);                 
slab_status_t slab_free(void *ptr);            


void slab_stats(size_t *units, size_t *free_bytes, size_t *largest);

size_t slab_report_leaks(size_t max_print);     
size_t slab_check(void);                        
#endif