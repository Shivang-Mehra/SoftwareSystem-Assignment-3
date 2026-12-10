#ifndef ALLOCATOR_H
#define ALLOCATOR_H
#include <stddef.h>

#ifndef USE_BEST_FIT
#define USE_BEST_FIT 1
#endif

#ifndef USE_MERGE
#define USE_MERGE 1
#endif

/* Arena sizes. MEM_SIZE is their total, which the stress test uses for utilization and BTF. */
#define TINY_ZONE_SIZE    (1u * 1024 * 1024)
#define SMALL_ZONE_SIZE   (3u * 1024 * 1024)
#define MEDIUM_ZONE_SIZE  (6u * 1024 * 1024)
#define MEM_SIZE          (TINY_ZONE_SIZE + SMALL_ZONE_SIZE + MEDIUM_ZONE_SIZE)

typedef enum { ZONE_TINY, ZONE_SMALL, ZONE_MEDIUM, ZONE_COUNT } zone_id_t;

void *smalloc(size_t num_bytes);
void sfree(void *mem_ptr);
void allocator_list_dump(void);
size_t allocator_free_mem_size(void);
size_t allocator_req_mem(size_t payload_size);

/* Combined over all zones: nodes and free_bytes are sums, largest is the max. */
void allocator_stats(size_t *nodes, size_t *free_bytes, size_t *largest);
/* Same figures for one zone (for per-zone fragmentation in the README). */
void allocator_zone_stats(zone_id_t zone, size_t *nodes, size_t *free_bytes, size_t *largest);
size_t allocator_zone_size(zone_id_t zone);

#endif