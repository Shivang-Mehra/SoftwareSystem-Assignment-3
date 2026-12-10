# Custom Memory Allocator (`smalloc` / `sfree`)

Our own versions of `malloc` and `free`, managing a block of memory obtained from the OS with `mmap`. The project is about free-space management: free lists, splitting blocks, best-fit allocation and merging neighbouring free blocks.

## Files

| File | Purpose |
|---|---|
| `freelist.h` / `freelist.c` | The free list: block header type and list operations (find, split, insert, print). Knows nothing about `mmap`. |
| `allocator.h` / `allocator.c` | `smalloc`, `sfree`, `merge`, the `mmap` wrapper and the helper functions used by the tests. Uses the freelist API. |
| `main.c` | The provided basic test program (unchanged). |



## Sections 1–3: the allocator

### Memory layout

One block of `MEM_SIZE` bytes is requested with `mmap` on the first `smalloc` call. Every piece of it, free or allocated, starts with a header:

```c
typedef struct __common_header_t {
    int size;                          // usable bytes after the header
    struct __common_header_t *next;    // next free block (NULL if last or allocated)
} common_header_t;
```

A free block's header is a node in the free list. An allocated block's header just remembers its size. No separate memory is used for the list.

```
[header|..user data..][header|....free space....][header|..user data..]
```

`HEADER_SIZE` is `sizeof(common_header_t)`: 16 bytes on 64-bit systems, so output differs from the handout's 8-byte examples.

### smalloc

1. On first use, `mmap` the memory and make the free list one big free block.
2. Scan the whole list and pick the **smallest** free block that fits (best-fit).
3. Return `NULL` if none fits. Otherwise **split** it: the front becomes the allocation, and a new header after it describes the leftover free space. Return a pointer just past the allocation's header.

```
before:  [hdr: 892 free ..........................]
after:   [hdr: 100][100 user bytes][hdr: 776 free ....]
```

### sfree

1. Do nothing if the pointer is `NULL`.
2. The header is `HEADER_SIZE` bytes before the pointer.
3. Insert the block into the free list **sorted by address**, then **merge** it with free neighbours. Because the list is sorted, a block touching the freed one in memory is always its neighbour in the list. Merge absorbs the next block if it starts where this one ends, then lets the previous block absorb this one if it ends where this one starts.

### API (`allocator.h`)

| Function | Description |
|---|---|
| `void *smalloc(size_t num_bytes)` | Allocate bytes; `NULL` on failure or for 0 bytes. |
| `void sfree(void *mem_ptr)` | Free a block from `smalloc`; `NULL` is ignored. |
| `void allocator_list_dump(void)` | Print the free list as `[size] -> [size] -> ...`. |
| `size_t allocator_free_mem_size(void)` | Total free usable bytes. |
| `size_t allocator_req_mem(size_t n)` | `n` plus the header size. |

### Design notes and limitations

- A `memory_ready` flag (not "is the list empty?") decides whether to `mmap`, because the list is also empty when all memory is allocated.
- If the leftover after an allocation is too small to hold a header, the whole block is handed out with its original size, so no bytes are lost.
- Best-fit scans the whole list, so it is slower than first-fit.
- Not implemented: alignment, thread safety, double-free detection, `munmap`. Using a block after freeing it corrupts the free list, since list nodes live inside free blocks.
- `freelist_find_first_fit` and `freelist_add_to_front` are no longer used by `allocator.c`.

### Results so far

- **Core allocator:** the 1 KB walkthrough from the handout (allocate 100, allocate 100, free the first, allocate 50, allocate 200) gave free lists `[892]`, `[776]`, `[100] [776]`, `[34] [776]`, `[34] [560]`.
- **Basic test (`main.c`):** runs unchanged. With 45 allocations it completes without failure. With the count raised to 200 it failed after 56 allocations with 4 bytes free, because of external fragmentation.
- **Best-fit:** with holes of 100 and 40 bytes, a 30-byte request used the 40-byte hole.
- **Merge:** after freeing 30 small blocks in random order, the list collapsed back to the original large block(s). Without merge it stayed as many tiny pieces.
- The basic test cannot tell first-fit from best-fit; merge is the visible difference.

