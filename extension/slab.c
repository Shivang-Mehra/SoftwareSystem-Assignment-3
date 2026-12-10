#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "slab.h"
#include "allocator.h"      /* TINY_ZONE_SIZE, ALLOC_DEBUG */

#define PAGE_SIZE    4096u
#define NO_PAGE      (-1)
#define NO_CHUNK     0xFFFFu    
#define PAGE_UNUSED  0xFFu     

static const unsigned class_size[] = { 16, 32, 48, 64, 96, 128, 192, 240 };
#define N_CLASSES ((int)(sizeof class_size / sizeof class_size[0]))

typedef struct {
    uint16_t free_head;     
    uint16_t bump;          
    uint16_t used;         
    uint8_t  cls;          
    int      prev, next;    
#if ALLOC_DEBUG
    uint64_t live[4];       
#endif
} page_t;

static char *base;
static size_t n_pages;
static page_t pages[TINY_ZONE_SIZE / PAGE_SIZE];
static int partial[N_CLASSES];      
static int pool;                    
static size_t pool_count;

static unsigned capacity(int c)
{
    return PAGE_SIZE / class_size[c];
}

static char *page_addr(int pi)
{
    return base + (size_t)pi * PAGE_SIZE;
}

static int class_for(size_t bytes)
{
    if (bytes == 0) {
        return -1;
    }
    for (int c = 0; c < N_CLASSES; c++) {
        if (bytes <= class_size[c]) {
            return c;
        }
    }
    return -1;
}

static void push_partial(int c, int pi)
{
    pages[pi].prev = NO_PAGE;
    pages[pi].next = partial[c];
    if (partial[c] != NO_PAGE) {
        pages[partial[c]].prev = pi;
    }
    partial[c] = pi;
}

static void unlink_partial(int c, int pi)
{
    page_t *pg = &pages[pi];
    if (pg->prev != NO_PAGE) {
        pages[pg->prev].next = pg->next;
    } else {
        partial[c] = pg->next;
    }
    if (pg->next != NO_PAGE) {
        pages[pg->next].prev = pg->prev;
    }
}

static void release_page(int pi)
{
    pages[pi].cls = PAGE_UNUSED;
    pages[pi].used = 0;
    pages[pi].next = pool;
    pool = pi;
    pool_count++;
}

static int take_page(void)
{
    int pi = pool;
    if (pi != NO_PAGE) {
        pool = pages[pi].next;
        pool_count--;
    }
    return pi;
}

#if ALLOC_DEBUG
#define BIT_GET(pg, i)   (((pg)->live[(i) / 64] >> ((i) % 64)) & 1u)
#define BIT_SET(pg, i)   ((pg)->live[(i) / 64] |= (uint64_t)1 << ((i) % 64))
#define BIT_CLEAR(pg, i) ((pg)->live[(i) / 64] &= ~((uint64_t)1 << ((i) % 64)))
#endif

void slab_init(void *memory, size_t bytes)
{
    base = (char *)memory;
    n_pages = bytes / PAGE_SIZE;
    if (n_pages > sizeof pages / sizeof pages[0]) {
        n_pages = sizeof pages / sizeof pages[0];
    }
    for (int c = 0; c < N_CLASSES; c++) {
        partial[c] = NO_PAGE;
    }
    pool = NO_PAGE;
    pool_count = 0;
    for (size_t pi = n_pages; pi-- > 0; ) {     
        release_page((int)pi);
    }
}

void *slab_alloc(size_t bytes)
{
    int c = class_for(bytes);
    if (c < 0) {
        return NULL;
    }

    int pi = partial[c];
    if (pi == NO_PAGE) {                       
        pi = take_page();
        if (pi == NO_PAGE) {
            return NULL;
        }
        page_t *fresh = &pages[pi];
        fresh->free_head = NO_CHUNK;
        fresh->bump = 0;
        fresh->used = 0;
        fresh->cls = (uint8_t)c;
#if ALLOC_DEBUG
        memset(fresh->live, 0, sizeof fresh->live);
#endif
        push_partial(c, pi);
    }

    page_t *pg = &pages[pi];
    unsigned size = class_size[c];
    unsigned off;
    if (pg->free_head != NO_CHUNK) {            
        off = pg->free_head;
        uint16_t link;
        memcpy(&link, page_addr(pi) + off, sizeof link);
        pg->free_head = link;
    } else {                                    
        off = (unsigned)pg->bump * size;
        pg->bump++;
    }
    pg->used++;
#if ALLOC_DEBUG
    BIT_SET(pg, off / size);
#endif
    if (pg->used == capacity(c)) {             
        unlink_partial(c, pi);
    }
    return page_addr(pi) + off;
}

slab_status_t slab_free(void *ptr)
{
    size_t rel = (size_t)((char *)ptr - base);
    int pi = (int)(rel / PAGE_SIZE);
    unsigned off = (unsigned)(rel % PAGE_SIZE);
#if ALLOC_DEBUG
    if ((size_t)pi >= n_pages) {
        return SLAB_BAD_POINTER;
    }
#endif
    page_t *pg = &pages[pi];

#if ALLOC_DEBUG
    if (pg->cls == PAGE_UNUSED) {
        return SLAB_BAD_POINTER;                
    }
    unsigned s = class_size[pg->cls];
    if (off % s != 0 || off / s >= pg->bump) {
        return SLAB_BAD_POINTER;                
    }
    if (!BIT_GET(pg, off / s)) {
        return SLAB_DOUBLE_FREE;
    }
    BIT_CLEAR(pg, off / s);
#endif

    int c = pg->cls;
    int was_full = (pg->used == capacity(c));
    uint16_t link = pg->free_head;
    memcpy(page_addr(pi) + off, &link, sizeof link);
    pg->free_head = (uint16_t)off;
    pg->used--;

    if (pg->used == 0) {                        
        if (!was_full) {
            unlink_partial(c, pi);
        }
        release_page(pi);
    } else if (was_full) {                      
        push_partial(c, pi);
    }
    return SLAB_OK;
}

void slab_stats(size_t *units, size_t *free_bytes, size_t *largest)
{
    if (base == NULL) {                         /* nothing exists yet in tiny xone */
        *units = *free_bytes = *largest = 0;
        return;
    }
    *units = pool_count;
    *free_bytes = pool_count * PAGE_SIZE;
    *largest = pool_count ? SLAB_MAX_PAYLOAD : 0;
    for (int c = 0; c < N_CLASSES; c++) {
        for (int pi = partial[c]; pi != NO_PAGE; pi = pages[pi].next) {
            size_t free_chunks = capacity(c) - pages[pi].used;
            (*units)++;
            *free_bytes += free_chunks * class_size[c];
            if (free_chunks > 0 && class_size[c] > *largest) {
                *largest = class_size[c];
            }
        }
    }
}

#if ALLOC_DEBUG

size_t slab_report_leaks(size_t max_print)
{
    size_t leaks = 0;
    for (size_t pi = 0; pi < n_pages; pi++) {
        page_t *pg = &pages[pi];
        if (pg->cls == PAGE_UNUSED) {
            continue;
        }
        for (unsigned i = 0; i < pg->bump; i++) {
            if (BIT_GET(pg, i)) {
                if (leaks < max_print) {
                    printf("  TINY: leaked %u-byte chunk at %p\n", class_size[pg->cls],
                           (void *)(page_addr((int)pi) + (size_t)i * class_size[pg->cls]));
                }
                leaks++;
            }
        }
    }
    return leaks;
}

size_t slab_check(void)
{
    size_t problems = 0;
    for (size_t pi = 0; pi < n_pages; pi++) {
        page_t *pg = &pages[pi];
        if (pg->cls == PAGE_UNUSED) {
            continue;
        }
        unsigned s = class_size[pg->cls];
        unsigned live = 0;
        for (int w = 0; w < 4; w++) {
            live += (unsigned)__builtin_popcountll(pg->live[w]);
        }
        if (live != pg->used || pg->used > pg->bump || pg->bump > capacity(pg->cls)) {
            printf("  TINY page %zu: record is inconsistent (used %u, live bits %u, bump %u)\n",
                   pi, pg->used, live, pg->bump);
            problems++;
            continue;
        }
        unsigned chain = 0;
        unsigned off = pg->free_head;
        while (off != NO_CHUNK && chain <= pg->bump) {
            if (off % s != 0 || off / s >= pg->bump || BIT_GET(pg, off / s)) {
                break;
            }
            uint16_t link;
            memcpy(&link, page_addr((int)pi) + off, sizeof link);
            off = link;
            chain++;
        }
        if (off != NO_CHUNK || chain != (unsigned)(pg->bump - pg->used)) {
            printf("  TINY page %zu: free chain is damaged (a freed chunk was probably written to)\n", pi);
            problems++;
        }
    }
    return problems;
}

#else

size_t slab_report_leaks(size_t max_print) { (void)max_print; return 0; }
size_t slab_check(void) { return 0; }

#endif
