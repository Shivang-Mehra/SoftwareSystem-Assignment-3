# Custom Memory Allocator (`smalloc` / `sfree`)

This is our own take on `malloc` and `free`, using memory we get from the OS with `mmap`. We started with a single free list, added best-fit and merging, stress tested it, split the heap into three size-class arenas, and then built two extensions on top.

| Part | What | Code | Write-up |
|---|---|---|---|
| Sections 1 to 3 | Single heap: free list, best-fit, merge | `single_heap/` | [Sections 1 to 3](#sections-13-the-allocator) |
| Task 4 | Stress testing the single heap | `single_heap/` | [Task 4](#task-4-stress-testing-the-allocator-version-2-single-heap) |
| Task 5 | TINY / SMALL / MEDIUM arenas | root folder | [Task 5](#task-5-size-class-arenas) |
| Task 6 | Debugging checks and a TINY slab allocator | `extension/` | [Task 6](#task-6-extensions) |

We kept each stage in its own folder so the earlier results can still be reproduced.

## Files

In each version, `freelist.c` handles the list itself (find, split, insert, statistics) and knows nothing about `mmap`. `allocator.c` provides `smalloc`, `sfree`, merging and the helpers the tests use.

| File | Purpose |
|---|---|
| `main.c` | The provided basic test, unchanged. |
| `allocator.*`, `freelist.*` | The zoned allocator (Task 5). |
| `zone_test.c` | Correctness test for the zones. |
| `allocation_stress_test.c` | Stress test with per-zone figures and the first-failure snapshot. |
| `run_zoned.py`, `zoned_results.csv` | Runs the zoned stress test and stores the results. |
| `single_heap/` | The single-heap allocator, its stress test, `sweep.py` and the Task 4 results. |
| `extension/` | The zoned allocator plus `slab.c`, `debug_test.c`, `slab_test.c` and `bench.c`. |

## Building and running

You'll need Linux, macOS or WSL, since the code relies on `mmap`.

Zoned allocator, from the root folder:

```
gcc -Wall -Wextra main.c allocator.c freelist.c -o basic_test && ./basic_test
gcc -Wall -Wextra zone_test.c allocator.c freelist.c -o zone_test && ./zone_test
```

The handout's 1024-byte test runs on the single heap. First set `MEM_SIZE` to `1024` in `single_heap/allocator.h`, then:

```
cp main.c single_heap/
cd single_heap
gcc -Wall -Wextra main.c allocator.c freelist.c -o basic_test && ./basic_test
```

`main.c` has to be copied in, otherwise it picks up the root `allocator.h`. Set `MEM_SIZE` back to `(10 * 1024 * 1024)` before running the stress tests.

### Compile-time switches

| Switch | Default | Meaning |
|---|---|---|
| `USE_BEST_FIT` | 1 | 1 = best-fit, 0 = first-fit |
| `USE_MERGE` | 1 | 1 = `sfree` merges neighbouring free blocks, 0 = it only inserts them in address order |
| `USE_SLAB` | 0 | `extension/` only: slab allocator for the TINY zone |
| `ALLOC_DEBUG` | 0 | `extension/` only: double-free, bad-pointer, write-after-free and leak detection |

## Sections 1–3: the allocator

### Memory layout

In the single-heap version, one block of `MEM_SIZE` bytes is requested with `mmap` on the first `smalloc` call. Every piece of it, free or allocated, starts with a header:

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
2. Scan the whole list and pick the **smallest** free block that fits (best-fit; first-fit with `USE_BEST_FIT=0`).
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
- Not implemented in the core allocator: alignment (the slab chunks of Task 6 are 16-byte aligned), thread safety, `munmap`. Double-free detection is available as the optional `ALLOC_DEBUG` switch (Task 6). In the default build, using a block after freeing it corrupts the free list, since list nodes live inside free blocks.
- `freelist_find_first_fit` is used when `USE_BEST_FIT=0` (Task 4). `freelist_add_to_front` is no longer used by `allocator.c`.

### Results so far

- **Core allocator:** the 1 KB walkthrough from the handout (allocate 100, allocate 100, free the first, allocate 50, allocate 200) gave free lists `[892]`, `[776]`, `[100] [776]`, `[34] [776]`, `[34] [560]`.
- **Basic test (`main.c`):** runs unchanged. With 45 allocations it completes without failure. With the count raised to 200 it failed after 56 allocations with 4 bytes free, because of external fragmentation.
- **Best-fit:** with holes of 100 and 40 bytes, a 30-byte request used the 40-byte hole.
- **Merge:** after freeing 30 small blocks in random order, the list collapsed back to the original large block(s). Without merge it stayed as many tiny pieces.
- The basic test cannot tell first-fit from best-fit; merge is the visible difference.

## Task 4: Stress testing the allocator (Version 2, single heap)

### Method

We used `single_heap/allocation_stress_test.c`, which makes 50,000 random `smalloc` requests against a 10 MB heap. It keeps up to `LIVE` = 512 allocations alive, replacing them round-robin, and frees a random one every `D_FREQ` = 128 requests to punch holes in the heap. After each request it records the free-list length and the external fragmentation `1 - L/F` (L = largest free block, F = total free bytes). The first time `smalloc` fails, it also takes a snapshot of how much had been served, how much was still free and how big the failing request was.

The allocator has two compile-time switches, so every case is the same code built with different flags:

| Switch | 0 | 1 |
|---|---|---|
| `USE_BEST_FIT` | first-fit | best-fit |
| `USE_MERGE` | `sfree` only inserts the block in address order | `sfree` also calls `merge` to coalesce adjacent free blocks |

`sweep.py` does the repetitive part: it builds each configuration, runs it 5 times and writes every run to `sweep_results.csv`, with the averages in `sweep_summary.csv`. The test seeds `rand()` from the clock, so no two runs are identical. The tables below are 5-run means. To reproduce them:

```
cd single_heap
python3 sweep.py --fix-size-macro
```

This overwrites the two CSV files.

The provided test defines `MAX_REQ_SIZE` as `32 * 1024` without parentheses, so `rand() % MAX_REQ_SIZE` evaluates as `(rand() % 32) * 1024`. All runs here use the parenthesised form `(32 * 1024)`, which gives uniformly random sizes up to 32 KB, as the comment in the file describes.

### Cases 1 to 3: fit strategy and merging (default parameters)

| Case | Fit | Merge | Runs with a failure | Successful allocations | Success (requests) | BTF | Utilization at failure | Final free-list length | Max free-list length | Final ext. frag. | Max ext. frag. |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | first | off | 5/5 | 19,434 | 38.9% | 1.86 | 0.79 | 15,020 | 15,020 | 0.9988 | 0.9989 |
| 2 | best | off | 5/5 | 27,913 | 55.8% | 2.56 | 0.81 | 16,342 | 16,342 | 0.9980 | 0.9981 |
| 3a | first | on | 0/5 | 50,000 | 100% | n/a | n/a | 105.6 | 107.6 | 0.346 | 0.575 |
| 3b | best | on | 0/5 | 50,000 | 100% | n/a | n/a | 110.8 | 118.4 | 0.386 | 0.577 |

BTF (bytes-to-failure turnover) is how many heap-sizes of data were requested before the first failure; it is only defined when a failure occurs.

**Merging is the dominant effect.** Without it, freed blocks never rejoin, so the free list grows to 15,000 to 16,000 fragments and fragmentation approaches 1: the largest free block is a tiny fraction of the free memory. Every no-merge run failed, serving only 39% (first-fit) or 56% (best-fit) of requests. With merging, no run failed, the free list stayed near 100 to 110 blocks, and fragmentation stayed below 0.6 throughout.

**The no-merge failures are caused by fragmentation, not by a full heap.** Mean utilization at the first failure was 0.79 (first-fit) and 0.81 (best-fit), so roughly a fifth of the heap was free when the first request failed. In every one of the ten runs the free memory at the first failure was 1.8 to 2.3 MB while the failing request was only 25 to 32 KB, so the memory was there but no single block was large enough.

**Best-fit tolerates fragmentation better than first-fit when merging is off.** Best-fit served about 37% more data before its first failure (BTF 2.56 against 1.86) and completed 56% of requests against 39%. The per-run ranges do not overlap (success 54.4 to 58.2% for best-fit against 38.3 to 39.2% for first-fit; BTF 2.11 to 2.95 against 1.74 to 1.96), so the difference is consistent across all five runs, although no formal statistical test was run. A plausible explanation is that first-fit repeatedly splits the large blocks near the head of the list, whereas best-fit uses the smallest adequate block and leaves large blocks intact. This experiment does not isolate that mechanism, so it is a hypothesis.

**With merging, first-fit and best-fit are not distinguishable here.** Their final list lengths (105.6 vs 110.8), final fragmentation (0.346 vs 0.386) and maxima (0.575 vs 0.577) are close, and neither failed. The per-run ranges overlap (final list length 99 to 113 vs 105 to 118; final fragmentation 0.25 to 0.44 vs 0.26 to 0.48), so no winner is claimed.

### Case 4: where merge-enabled allocation fails

Using best-fit with merge, one parameter at a time was changed while the others stayed at their defaults.

**`LIVE` (concurrently live allocations)**

| LIVE | Runs with a failure | Success (requests) | BTF* | Utilization at failure* | Final free-list length | Final ext. frag. | Max ext. frag. |
|---|---|---|---|---|---|---|---|
| 512 | 0/5 | 100% | n/a | n/a | 109.8 | 0.358 | 0.588 |
| 576 | 4/5 | 99.99% | 46.6 | 0.955 | 118.4 | 0.601 | 0.938 |
| 640 | 5/5 | 94.0% | 1.26 | 0.998 | 139.4 | 0.912 | 0.968 |
| 704 | 5/5 | 80.8% | 1.00 | 1.00 | 157.6 | 0.932 | 0.970 |
| 768 | 5/5 | 68.0% | 1.00 | 1.00 | 164.0 | 0.930 | 0.971 |
| 896 | 5/5 | 47.4% | 1.00 | 1.00 | 173.2 | 0.943 | 0.974 |

\* Averaged over the runs that had a failure only.

**`MAX_REQ_SIZE` (largest single request)**

| MAX_REQ_SIZE | Runs with a failure | Success (requests) | BTF* | Utilization at failure* | Final free-list length | Final ext. frag. | Max ext. frag. |
|---|---|---|---|---|---|---|---|
| 32 KB | 0/5 | 100% | n/a | n/a | 109.4 | 0.351 | 0.579 |
| 40 KB | 5/5 | 93.5% | 1.35 | 1.00 | 121.6 | 0.898 | 0.967 |
| 48 KB | 5/5 | 69.8% | 1.00 | 1.00 | 122.6 | 0.929 | 0.969 |
| 56 KB | 5/5 | 54.3% | 1.00 | 1.00 | 125.0 | 0.927 | 0.967 |
| 64 KB | 5/5 | 44.2% | 1.00 | 1.00 | 125.4 | 0.928 | 0.967 |

**`D_FREQ` (one random free every D_FREQ requests)**

| D_FREQ | Runs with a failure | Success (requests) | Final free-list length | Final ext. frag. | Max ext. frag. |
|---|---|---|---|---|---|
| 128 | 0/5 | 100% | 106.8 | 0.375 | 0.559 |
| 256 | 0/5 | 100% | 88.8 | 0.379 | 0.537 |
| 512 | 0/5 | 100% | 59.4 | 0.235 | 0.483 |
| 1024 | 0/5 | 100% | 38.8 | 0.260 | 0.474 |
| 4096 | 0/5 | 100% | 19.0 | 0.240 | 0.489 |

**Tipping point.** Merge-enabled best-fit first fails between `LIVE` = 512 (0/5 runs fail) and `LIVE` = 576 (4/5), and between `MAX_REQ_SIZE` = 32 KB (0/5) and 40 KB (5/5). These brackets were not narrowed further. With uniformly random sizes the average request is half the cap, so the expected live data is `LIVE` x 16 KB (about 8 MB at 512 and 9 MB at 576) in a 10 MB heap, and 512 x 20 KB (about 10 MB) at a 40 KB cap. The failures therefore begin when the expected live data approaches the heap size.

**Cause of the failures.** For each failing run, the free memory at the first failure can be compared with the size of the failing request. If free memory is smaller than the request, no allocator could have satisfied it (the heap is exhausted). If free memory is larger than the request, the memory existed but was split into pieces that were too small (fragmentation).
- **`LIVE` = 576 (borderline): fragmentation.** Failures are rare (99.99% of requests succeed) and late (BTF 33 to 75 over the 4 failing runs, i.e. tens of heap-sizes of data served first). At the failure, utilization was 0.95 to 0.96 and the free memory was 385 to 559 KB, 12 to 20 times the failing request of 27 to 32 KB, in all four failing runs. The heap is nearly full of live data, and that is what makes fragmentation bite: the few percent that remain free are split into holes too small for a large request.
- **`LIVE` >= 640 and `MAX_REQ_SIZE` >= 40 KB: mostly exhaustion.** Utilization at failure is 0.99 to 1.00 and BTF is 1.0 to 1.9, i.e. the live data fills the heap during the first pass. The free memory was smaller than the failing request in 4 of 5 runs at `LIVE` = 640 and 704, in all 5 runs at `LIVE` = 768 and 896, and in all 5 runs at every `MAX_REQ_SIZE` of 40 KB or more. In the remaining runs (one each at `LIVE` = 640 and 704) there was more free memory than the request, so fragmentation still played a part. The very high fragmentation values at these loads (0.90 to 0.97) should not be read as the cause, because with almost nothing free `1 - L/F` is large and noisy.
- **Trend.** Maximum fragmentation rises steadily with load (0.588 at `LIVE` = 512, 0.938 at 576), showing that merging keeps free space usable until the heap is almost full, and that the transition from "merging copes" to "merging fails" happens in a narrow band of load.

**`D_FREQ` does not produce a tipping point.** `D_FREQ` only controls how often an extra random block is freed. It can shrink the live set below `LIVE` slots, but never grow it past `LIVE` x average request size, which is about 8 MB at the default `LIVE` = 512, below the 10 MB heap. No value of `D_FREQ` alone can therefore exhaust the heap, and none failed. Larger `D_FREQ` values left fewer holes, so the final free list shortened from about 107 blocks to 19 and final fragmentation fell from 0.375 to 0.240.

### Limitations

- **Five runs per setting.** First-fit and best-fit with merge may differ by less than the run-to-run variation, so no ranking between them is claimed. The per-run rows in `sweep_results.csv` hold the spread.
- **Random seed.** The test seeds from the clock, so exact figures change between runs. Runs were spaced over a second apart so they use different seeds.
- **Averages over failing runs.** BTF and utilization at failure only exist for runs that had a failure, so the means for `LIVE` = 576 cover 4 runs, and BTF varies widely between them (33 to 75).
- **Utilization precision.** The test prints utilization to two decimals and counts allocator headers as used memory, so 1.00 means at least 0.995.
- **Tipping point resolution.** The tipping points are bracketed (512 to 576 for `LIVE`, 32 KB to 40 KB for `MAX_REQ_SIZE`), not pinned to a single value.
- **Size macro.** Results use the parenthesised `MAX_REQ_SIZE`; the provided file would give 1 KB-granular sizes and different numbers.

## Task 5: Size-class arenas

### Design

The single heap is replaced by three `mmap`-backed arenas, each with its own free list. Total memory is the same 10 MB as the single-heap experiments.

| Zone | Arena size | Serves requests of (header included) |
|---|---|---|
| TINY | 1 MB | up to 256 bytes |
| SMALL | 3 MB | 257 bytes to 8 KB |
| MEDIUM | 6 MB | above 8 KB, up to 32 KB |

- **Zone record.** Each zone holds its base address, size, size limit and the head of its own free list. All free-list functions (find, split, insert in address order, statistics) take the zone as an argument, so the same code serves all three arenas and a zone's list is never touched by another zone's operations.
- **`smalloc`.** The request size plus the 16-byte header selects the first zone to try. If that zone has no block large enough, the request escalates to the next larger zone, as in the algorithm given in the assignment. If no zone can serve it, `smalloc` returns NULL. Within a zone the search is best-fit, and the split rules are unchanged from the single-heap version.
- **Lazy creation.** A zone is mapped with `mmap` the first time it is needed. Whether a zone exists is decided by its base address, not by whether its free list is empty, because a completely allocated zone also has an empty list and must not be mapped again.
- **`sfree`.** The zone is identified from the pointer's address by checking which arena's address range contains it, then the block is inserted into that zone's list in address order and merged with adjacent free blocks. A pointer that belongs to no arena is ignored. Merging cannot cross zones because each zone has a separate list.
- **Size limits.** Limits include the header, so the largest payload that can be served is 32,752 bytes. A request of 32,753 bytes or more (header included over 32 KB) fits no zone and returns NULL.
- **Statistics.** The stress test's combined figures sum the free-block counts and free bytes over the three zones and take the largest free block over all zones. A request cannot span zones, so the largest blocks are not added. Per-zone figures use each zone's own L and F.

Correctness was checked with a small test: requests either side of every zone boundary go to the expected zone; after freeing every block each zone returns to a single free block of its full size; freeing NULL or a foreign pointer is ignored; and requests escalate to a larger zone once TINY is full.

### Method

We reused the Task 4 stress test with the same parameters (50,000 requests, `LIVE` = 512, `D_FREQ` = 128, sizes up to 32 KB), and extended it to print fragmentation for each zone, plus each zone's free bytes and largest free block at the first failure. Only the output changed, not the allocator. We ran the zoned version (best-fit, merge on) 5 times and compared it with the 10 MB single heap from Task 4, Case 3. Figures are means, with the range across runs in brackets. Individual runs are in `zoned_results.csv`.

To run it again (this overwrites that file):

```
python3 run_zoned.py --stress allocation_stress_test.c
```

### Results: zoned allocator

| Metric | Value |
|---|---|
| Total heap size | 10 MB |
| Total requests | 50,000 |
| Bytes requested / allocated (all requests) | 780.5 MB / 462.0 MB (460.6 to 464.1) |
| Successful allocations | 36,680 (36,530 to 36,820) |
| Successful requests | 73.4% (73.1 to 73.6) |
| Requested bytes that were allocated | 59.2% (59.0 to 59.5) |
| Requests before first failure | 413 (391 to 435) |
| Bytes allocated before first failure | 6.41 MB (6.34 to 6.48) |
| Free memory at first failure | 3.61 MB (3,629 to 3,782 KB) |
| Size of the failing request | 22.9 KB (13.5 to 28.1) |
| Utilization at first failure | 0.64 (0.63 to 0.65) |
| Bytes-to-failure turnover (BTF) | 0.642 x MEM_SIZE (0.63 to 0.65) |
| Free-list length, final / maximum | 142.8 (137 to 147) / 149.4 (141 to 154) |
| Overall external fragmentation, final / maximum | 0.394 (0.378 to 0.421) / 0.559 (0.500 to 0.576) |

External fragmentation (1 - L/F) per zone:

| Zone | Final | Maximum |
|---|---|---|
| TINY | 0.0004 (0.0002 to 0.0006) | 0.0014 (0.0014 to 0.0016) |
| SMALL | 0.047 (0.022 to 0.080) | 0.101 (0.080 to 0.136) |
| MEDIUM | 0.936 (0.918 to 0.952) | 0.971 (0.969 to 0.972) |
| Overall (combined L and F) | 0.394 | 0.559 |

### Comparison with the single heap (10 MB, best-fit + merge)

| Metric | Zoned | Single heap |
|---|---|---|
| Successful requests | 73.4% (73.1 to 73.6) | 100% (no failures) |
| Requested bytes allocated | 59.2% (59.0 to 59.5) | 100% |
| BTF | 0.642 (0.63 to 0.65) | no failure occurred |
| Final free-list length | 142.8 (137 to 147) | 110.8 (105 to 118) |
| Maximum free-list length | 149.4 (141 to 154) | 118.4 (116 to 122) |
| Overall final fragmentation | 0.394 (0.378 to 0.421) | 0.386 (0.256 to 0.477) |
| Overall maximum fragmentation | 0.559 (0.500 to 0.576) | 0.577 (0.525 to 0.632) |

### Observations

**On this workload the single heap is clearly better.** It completed every request in all five runs, while the zoned allocator completed 73%, with the first failure after about 413 requests. The success-rate and free-list-length ranges do not overlap.

**The failures come from the fixed MEDIUM zone being too small for this workload.** Requests are spread evenly up to 32 KB, so about three quarters of them are above 8 KB and go to MEDIUM. With 512 live blocks that is roughly 7.8 MB of live data (an estimate from the average request size) wanting to fit in a 6 MB arena. The measurements agree: the first failure comes after about 6.4 MB has been served (BTF 0.64, close to MEDIUM's 6 MB), at which point utilization is 0.64 and 3.6 MB of the heap is still free. That free memory lies in TINY and SMALL, which this workload barely fills, and a failing MEDIUM request cannot use it, because escalation only goes to larger zones and MEDIUM has none. The single heap pools all 10 MB, so it never has this problem. The per-zone snapshot below confirms this.

**Fragmentation within the small zones is very low.** TINY stays near 0 and SMALL stays below about 0.14 throughout, so grouping requests by size does keep these arenas' free space usable. MEDIUM reaches 0.94 at the end of the run, but it is nearly full, and when little memory is free `1 - L/F` is large and noisy, so this figure mostly reflects the zone being exhausted and should not be read as fragmentation alone.

**The overall fragmentation figure does not separate the two designs.** Final overall fragmentation is 0.394 for the zoned allocator against 0.386 for the single heap, and the maxima are 0.559 against 0.577; in both cases the ranges overlap. Part of the zoned value is free memory sitting in the wrong zone, which cannot occur in a single heap, so the per-zone figures are more informative than the overall one.

**The zoned free list is longer.** The final list has about 143 blocks against about 111, and the ranges do not overlap. A plausible reason is that the nearly full MEDIUM zone breaks up into many small free pieces, but this experiment does not isolate it.

**Zoning trades flexibility for isolation.** Isolation keeps small, short-lived blocks from fragmenting the large free areas, as the low TINY and SMALL fragmentation shows. The cost is that spare capacity in one zone cannot serve another. Whether that cost is worth paying depends on how well the fixed zone sizes (1, 3 and 6 MB) match the request distribution. They fit a workload with more small requests than this one, and this test (uniform sizes up to 32 KB) is heavily weighted towards MEDIUM. A workload with more small requests would probably favour the zoned design, but that was not tested here.

### First-failure snapshot: where the free memory was

At the first failed allocation the stress test records each zone's free bytes and largest free block, so the explanation above can be checked directly (same five runs as the tables above).

| Quantity at the first failure | Mean (min to max) |
|---|---|
| Failing request | 22.9 KB (13.5 to 28.1) |
| TINY free | 1,024 KB (1,024 to 1,024) of 1,024 KB |
| SMALL free | 2,652 KB (2,574 to 2,746) of 3,072 KB |
| MEDIUM free | 18.6 KB (1.4 to 31.3) of 6,144 KB |
| MEDIUM largest free block | 14.4 KB (1.4 to 23.5) |

In all five runs the failing request was between 13.5 and 28.1 KB, so it was a MEDIUM request (above 8 KB) that fit within the 32,752-byte limit, and it failed because MEDIUM had no free block that large. On average MEDIUM had 18.6 KB free in total, while TINY and SMALL together held 3,676 KB of the 3,694 KB free, or 99.5%. This confirms that the failures are caused by free memory sitting in the wrong zone, not by the heap being full.

### Limitations

- **Five runs for each version.** The test seeds `rand()` from the clock, so exact figures change between runs; runs were spaced over a second apart.
- **Fixed zone sizes.** The 1, 3 and 6 MB split comes from the assignment, so the mismatch with this workload was not tuned away.
- **Requests above 32,752 bytes.** About 0.05% of requests (32,753 to 32,768 bytes) fit no zone and are counted as failures. None was the first failure in the five runs reported here, but it happened in two of ten further runs made while developing the measurement (once at request 12, with 9 MB free). When it does, first-failure metrics (requests before failure, BTF) are cut short, so they should be read as typical values, not guaranteed ones. The single heap has no such limit.
- **Escalation counts were not measured.** The snapshot shows where free memory was at the first failure, not how often requests moved up a zone.
- **Size macro.** As in Task 4, `MAX_REQ_SIZE` is parenthesised. The provided definition `32 * 1024` would give sizes in steps of 1 KB and different numbers.
- **One workload.** Conclusions about zoning apply to this request distribution only.

## Task 6: Extensions

Two extensions were added to the size-class allocator from Task 5. Both are compile-time switches that are **off by default**, so the Task 4 and 5 results are unchanged unless a switch is turned on (checked below).

| Switch | Extension | Files |
|---|---|---|
| `-DALLOC_DEBUG=1` | Debugging and memory safety | `allocator.c`, `freelist.h`, `slab.c` |
| `-DUSE_SLAB=1` | Slab (fixed-size chunk) allocator for the TINY zone | `slab.c`, `slab.h`, `allocator.c` |

Everything for this task is in `extension/`. The commands under [Reproducing](#reproducing) should be run from inside that folder.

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
cd extension

# tests
gcc -Wall -Wextra -O1 -I . -DALLOC_DEBUG=1 debug_test.c allocator.c freelist.c slab.c -o debug_test && ./debug_test
gcc -Wall -Wextra -O1 -I . -DUSE_SLAB=1 -DALLOC_DEBUG=1 debug_test.c allocator.c freelist.c slab.c -o debug_test_slab && ./debug_test_slab
gcc -Wall -Wextra -O1 -I . -DUSE_SLAB=1 slab_test.c allocator.c freelist.c slab.c -o slab_test && ./slab_test

# benchmarks (modes: capacity, churn, mixed; the number is the random seed)
gcc -O2 -I . bench.c allocator.c freelist.c slab.c -o bench_list && ./bench_list churn 1
gcc -O2 -I . -DUSE_SLAB=1 bench.c allocator.c freelist.c slab.c -o bench_slab && ./bench_slab churn 1

# stress test with the slab on
python3 run_zoned.py --runs 5 --stress ../allocation_stress_test.c --cflags=-DUSE_SLAB=1
```
