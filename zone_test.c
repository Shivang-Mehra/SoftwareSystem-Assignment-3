/* Hand checks for the zoned allocator. Build:
 *   gcc -Wall -Wextra -g -o zone_test zone_test.c allocator.c freelist.c
 */
#include <assert.h>
#include <stdio.h>
#include "allocator.h"
#include "freelist.h"

static void print_zone_stats(const char *label)
{
    static const char *names[ZONE_COUNT] = { "TINY", "SMALL", "MEDIUM" };
    printf("%s\n", label);
    for (int z = 0; z < ZONE_COUNT; z++) {
        size_t nodes, free_bytes, largest;
        allocator_zone_stats((zone_id_t)z, &nodes, &free_bytes, &largest);
        printf("  %-6s blocks=%zu free=%zu largest=%zu\n", names[z], nodes, free_bytes, largest);
    }
}

int main(void)
{
    /* 1. Requests of different sizes, including the boundaries (header is 16 bytes). */
    size_t sizes[] = { 1, 100, 240, 241, 300, 5000, 8176, 8177, 20000, 32752, 32753, 40000 };
    int count = sizeof sizes / sizeof sizes[0];
    void *ptrs[64];
    int live = 0;

    printf("Requests (payload bytes):\n");
    for (int i = 0; i < count; i++) {
        void *p = smalloc(sizes[i]);
        printf("  %6zu -> %s\n", sizes[i], p ? "ok" : "NULL");
        if (p) {
            ptrs[live++] = p;
        }
    }
    assert(smalloc(0) == NULL);

    print_zone_stats("After allocating:");
    allocator_list_dump();

    /* 2. Free everything: with merge on, each zone must return to a single block. */
    for (int i = 0; i < live; i++) {
        sfree(ptrs[i]);
    }
    sfree(NULL);          /* must be ignored */
    int not_ours;
    sfree(&not_ours);     /* must be ignored, not crash */

    print_zone_stats("After freeing everything:");
#if USE_MERGE
    for (int z = 0; z < ZONE_COUNT; z++) {
        size_t nodes, free_bytes, largest;
        allocator_zone_stats((zone_id_t)z, &nodes, &free_bytes, &largest);
        assert(nodes == 1);
        assert(free_bytes == allocator_zone_size((zone_id_t)z) - HEADER_SIZE);
    }
    puts("PASS: every zone is back to one block");
#else
    puts("(merge is off, so zones are not expected to be back to one block)");
#endif

    /* 3. Escalation: fill TINY with 100-byte requests; later ones must land in a larger zone. */
    size_t made = 0;
    void *p;
    while (made < 9600 && (p = smalloc(100)) != NULL) {
        made++;
    }
    size_t nodes, free_bytes, largest;
    allocator_zone_stats(ZONE_TINY, &nodes, &free_bytes, &largest);
    printf("Allocated %zu blocks of 100 bytes; TINY has %zu bytes free\n", made, free_bytes);
    assert(free_bytes < 200);
    assert(made > TINY_ZONE_SIZE / (100 + HEADER_SIZE));   /* more than TINY alone could hold */
    puts("PASS: requests escalated to a larger zone when TINY was full");

    return 0;
}