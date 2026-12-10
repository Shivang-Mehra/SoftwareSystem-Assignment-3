#include "freelist.h"
#include <stdio.h>

void freelist_init(zone_t *zone, void *memory, size_t total_bytes)
{
    zone->head = (common_header_t *)memory;
    zone->head->size = (int)(total_bytes - HEADER_SIZE);
    zone->head->next = NULL;
}

common_header_t *freelist_head(const zone_t *zone)
{
    return zone->head;
}

common_header_t *freelist_find_first_fit(zone_t *zone, size_t bytes_wanted, common_header_t **block_before)
{
    common_header_t *before = NULL;
    common_header_t *current = zone->head;

    while (current != NULL) {
        if ((size_t)current->size >= bytes_wanted) {
            *block_before = before;
            return current;
        }
        before = current;
        current = current->next;
    }
    return NULL;
}

common_header_t *freelist_find_best_fit(zone_t *zone, size_t bytes_wanted, common_header_t **block_before)
{
    common_header_t *best = NULL;
    common_header_t *best_before = NULL;
    common_header_t *before = NULL;
    common_header_t *current = zone->head;

    while (current != NULL) {
        if ((size_t)current->size >= bytes_wanted) {
            if (best == NULL || current->size < best->size) {
                best = current;
                best_before = before;
            }
        }
        before = current;
        current = current->next;
    }

    if (best != NULL) {
        *block_before = best_before;
    }
    return best;
}

void freelist_add_in_order(zone_t *zone, common_header_t *block, common_header_t **block_before)
{
    common_header_t *before = NULL;
    common_header_t *current = zone->head;

    while (current != NULL && current < block) {
        before = current;
        current = current->next;
    }
    block->next = current;
    if (before != NULL) {
        before->next = block;
    } else {
        zone->head = block;
    }
    *block_before = before;
}

void *freelist_split_block(zone_t *zone, common_header_t *block_before, common_header_t *block, size_t bytes_wanted)
{
    common_header_t *replacement;

    if ((size_t)block->size > bytes_wanted + HEADER_SIZE + 8) {
        common_header_t *leftover =
            (common_header_t *)((char *)block + HEADER_SIZE + bytes_wanted);

        leftover->size = (int)(block->size - bytes_wanted - HEADER_SIZE);
        leftover->next = block->next;

        block->size = (int)bytes_wanted;
        replacement = leftover;
    } else {
        replacement = block->next;
    }

    if (block_before != NULL) {
        block_before->next = replacement;
    } else {
        zone->head = replacement;
    }
    block->next = BLOCK_ALLOCATED;
    return (char *)block + HEADER_SIZE;
}

void freelist_add_to_front(zone_t *zone, common_header_t *block)
{
    block->next = zone->head;
    zone->head = block;
}

size_t freelist_total_free(const zone_t *zone)
{
    size_t total = 0;
    for (common_header_t *block = zone->head; block != NULL; block = block->next)
        total += (size_t)block->size;
    return total;
}

void freelist_print(const zone_t *zone)
{
    if (zone->head == NULL) {
        printf("(empty)\n");
        return;
    }
    for (common_header_t *block = zone->head; block != NULL; block = block->next) {
        printf("[%d]", block->size);
        if (block->next != NULL) {
            printf(" -> ");
        }
    }
    printf("\n");
}

void freelist_count(const zone_t *zone, size_t *nodes, size_t *total, size_t *largest)
{
    *nodes = *total = *largest = 0;
    for (common_header_t *b = zone->head; b != NULL; b = b->next) {
        (*nodes)++;
        *total += (size_t)b->size;
        if ((size_t)b->size > *largest) {
            *largest = (size_t)b->size;
        }
    }
}