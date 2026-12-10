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

The same `allocation_stress_test.c` as in Task 4 was used with the same parameters (50,000 requests, `LIVE` = 512, `D_FREQ` = 128, `MAX_REQ_SIZE` = 32 KB with the macro parenthesised), extended to also print external fragmentation for each zone and, at the first failed allocation, each zone's free bytes and largest free block (output only, no change to the allocator). The zoned allocator (best-fit, merge enabled) was run 5 times. The comparison baseline is the single-heap allocator at the same 10 MB with best-fit and merge (Task 4, Case 3), also 5 runs. All figures are means with the minimum to maximum across runs in brackets. Per-run values are in `zoned_results.csv`.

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