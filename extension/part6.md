## Task 6: Extensions

Two extensions were added to the size-class allocator from Task 5. Both are compile-time switches that are **off by default**, so the Task 4 and 5 results are unchanged unless a switch is turned on (checked below).

| Switch | Extension | Files |
|---|---|---|
| `-DALLOC_DEBUG=1` | Debugging and memory safety | `allocator.c`, `freelist.h`, `slab.c` |
| `-DUSE_SLAB=1` | Slab (fixed-size chunk) allocator for the TINY zone | `slab.c`, `slab.h`, `allocator.c` |

Building with a switch needs `slab.c` in the source list only when `USE_SLAB=1` (or when `ALLOC_DEBUG=1` is combined with it); the existing build commands still work with both switches off.

### Extension A: debugging and memory safety

**What it detects**

| Problem | How it is detected |
|---|---|
| Double free | Every allocated block's header holds a marker value in its otherwise unused `next` field. `sfree` rejects a block that is not marked as allocated, and does so *before* touching the free list. |
| Free of a pointer that is not an allocation (stack variable, pointer into the middle of a block, impossible block size) | Not inside any arena, or no marker where the header should be, or a block size that runs past the arena. |
| Write to freed memory | Freed memory is filled with `0xDD`. `smalloc` checks that the part of the block it is about to hand out is still all `0xDD`, and `allocator_check_heap()` checks every free block. |
| Leaks | `allocator_report_leaks()` walks every arena block by block and lists those still marked allocated, with their address and size. |
| Corrupted heap | `allocator_check_heap()` also checks that block sizes tile each arena exactly and that the number of free blocks found by walking the heap equals the free-list length. |

Misuse is printed to `stderr` and counted (`allocator_error_count()`); the bad call is then ignored. The marker is the main safety gain: without it, a double free puts a block on the free list twice and makes the list loop forever (shown by the test below).

**Details that make it work**
- When two free blocks merge, the absorbed header is re-poisoned. Otherwise stale header bytes inside a free block would look like a write to freed memory.
- With `ALLOC_DEBUG=0` the marker is `NULL`, exactly the old behaviour, and none of the debug code is compiled.
- The poison check compares 8 bytes at a time. A first version compared byte by byte and made the mixed workload about 9 times slower; the word-wise version brings that down to about 3 times (below).

**Testing** (`debug_test.c`)
- 30 checks without the slab and 27 with it: leak report counts, a double free of an unmerged and of a merged block in each zone (reported, free list unchanged), bad pointers in each zone, a write to freed memory found by the heap check, and a write found when the block is reallocated.
- A random workload of 120,000 operations over all three zones with a double free injected on about 1 in 50 frees. The number of reported errors equals the number injected, no heap check fails, and every zone returns to one free block (all pages back in the pool for the slab).
- **Checking that the tests can fail.** Each safety check was removed in turn: without the marker check the test hangs (the double-freed list loops); without re-poisoning merged headers, without poisoning on free, or without the check on allocation, the corresponding tests fail.
- AddressSanitizer reports no errors in any of these runs.

**Cost** (mixed workload of the Task 4 style, 200,000 requests, three runs each)

| Build | ns per request |
|---|---|
| default | 538 (527 to 547) |
| `ALLOC_DEBUG=1` | 1,611 (1,565 to 1,700) |
| `ALLOC_DEBUG=1`, `USE_SLAB=1` | 1,625 (1,452 to 1,846) |

Debug mode is about 3 times slower here because it fills every freed block and scans every allocated one, which is proportional to block size (up to 32 KB). Success rates are identical to the default build in every run (74.79%, 74.50%, 74.44%), so it does not change what gets allocated.

**Limitations**
- A freed pointer whose block has been reallocated looks valid again, so a double free after reuse is not caught.
- A pointer into the middle of a block is only caught if the bytes where a header would be do not happen to equal the marker.
- Buffer overflows (writing past the end of a live block) are not detected; they overwrite the next header.
- Freed slab chunks are not poisoned. A write to one is caught only if it damages the chunk's free-chain link.
- The leak report gives address and size but not the call site, which would need extra header space.
- Not thread-safe.

### Extension B: slab allocator for the TINY zone

**Design**
- The 1 MB TINY arena is cut into 4 KB pages. A page is dedicated to one of eight size classes (16, 32, 48, 64, 96, 128, 192, 240 bytes) and cut into equal chunks. A request is rounded up to the smallest class that fits. Requests above 240 bytes still go to SMALL, as before.
- **No per-chunk header.** The page record says which class a page holds, and a pointer's page is found by division, so `sfree` needs no header in front of the chunk.
- Each page keeps a chain of freed chunks (the link is stored inside the free chunk) and a count of chunks never yet used, so a fresh page is not touched until it is needed. Each class keeps a list of pages that still have room. Allocation and free are therefore constant-time.
- When every chunk of a page is free, the page goes back to a shared pool and can then serve any class.
- Escalation works as before: when TINY is full, requests move up to SMALL.
- Chunks are 16-byte aligned. The list-based zones are not, because their 16-byte header is followed by data at whatever offset the previous request left (the cause of the misaligned-access warnings from UndefinedBehaviorSanitizer).
- Under `ALLOC_DEBUG=1` each page also keeps one bit per chunk, which gives exact double-free and bad-pointer detection and a leak report for slab chunks.

**Testing** (`slab_test.c`, 14 checks, run with and without `ALLOC_DEBUG`): alignment and distinct addresses for every request size from 1 to 240; 241 bytes does not use the slab; 16-byte requests fill all 256 pages with 256 chunks each; after freeing, the same pages hold 17 chunks of 240 bytes (pages are reused across classes); a page with one live chunk is kept and an empty page is released; a freed chunk is reused first; escalation to SMALL when TINY is full; statistics before the zone exists. This last test came from a real bug found while benchmarking: `slab_stats` looped forever if called before the slab was created, which would also have hung the stress test whenever its first requests were all large. The test hangs without the fix.

**Results**

*Speed* (2,000,000 allocate/free operations confined to TINY, 2,000 live objects, sizes 1 to 240, three runs each; includes about the same random-number cost in every build):

| TINY implementation | ns per operation |
|---|---|
| free list, best-fit | 292 (269 to 332) |
| free list, first-fit | 248 (246 to 249) |
| slab | 56.4 (56.2 to 56.6) |

The slab is about 5 times faster than best-fit and 4.4 times faster than first-fit, because it never searches.

*Capacity* (fill TINY with random sizes 1 to 240 until a request no longer fits in it, five seeds):

| TINY implementation | allocations | share of the 1 MB that is payload |
|---|---|---|
| free list (best-fit and first-fit give identical results when nothing is freed) | 7,697 | 88.3% |
| slab | 7,363 | 84.4% |

Here the slab is **worse**. A 16-byte header on a request that averages 120 bytes costs about 12%, but rounding requests up to a size class costs more (a 17-byte request takes a 32-byte chunk, nearly half wasted), and each page also loses its unused tail.

*Effect on the Task 5 stress test* (5 runs each, same parameters as Task 5):

| Build | Successful requests |
|---|---|
| default | 73.37% (72.67 to 73.94) |
| `USE_SLAB=1` | 73.26% (72.84 to 73.83) |
| `USE_SLAB=1`, `ALLOC_DEBUG=1` | 73.30% (72.8 to 73.51) |

No difference, as expected: only requests of 240 bytes or less reach TINY, which is under 1% of this workload (sizes are uniform up to 32 KB). The failure cause found in Task 5, MEDIUM filling while TINY and SMALL stay empty, is unchanged.

**Limitations**
- The slab trades space for speed here: more internal waste (up to about 47% for a single request) and, on this size distribution, 4 points less payload per megabyte. A finer set of classes would reduce the waste but needs more pages in use at once.
- A page holding one live chunk cannot be reused by another class, so a mostly empty page can stay pinned.
- With `USE_SLAB=1` the TINY statistics use different units: "free blocks" counts pages with room and the "largest free block" is the largest class that can still be served. In the stress output the TINY fragmentation column (about 0.9998) and the overall free-list length (about 395 instead of about 143) are therefore not comparable with the list-based figures. Use the success rate, BTF and the SMALL and MEDIUM columns when comparing.
- The size classes and the 4 KB page size are fixed by hand and were not tuned.
- Not thread-safe.

### Not done

Multithreaded arenas, the third direction in the assignment, were not attempted.

### Reproducing

```
# tests
gcc -Wall -Wextra -O1 -I . -DALLOC_DEBUG=1 debug_test.c allocator.c freelist.c slab.c -o debug_test && ./debug_test
gcc -Wall -Wextra -O1 -I . -DUSE_SLAB=1 -DALLOC_DEBUG=1 debug_test.c allocator.c freelist.c slab.c -o debug_test_slab && ./debug_test_slab
gcc -Wall -Wextra -O1 -I . -DUSE_SLAB=1 slab_test.c allocator.c freelist.c slab.c -o slab_test && ./slab_test

# benchmarks (modes: capacity, churn, mixed; the second argument is the random seed)
gcc -O2 -I . bench.c allocator.c freelist.c slab.c -o bench_list && ./bench_list churn 1
gcc -O2 -I . -DUSE_SLAB=1 bench.c allocator.c freelist.c slab.c -o bench_slab && ./bench_slab churn 1

# stress test with a switch on
python3 run_zoned.py --runs 5 --stress allocation_stress_test_zones.c --cflags=-DUSE_SLAB=1
```