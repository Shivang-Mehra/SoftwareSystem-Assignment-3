## Task 4: Stress testing the allocator (Version 2, single heap)

### Method

`allocation_stress_test.c` issues 50,000 random `smalloc` requests against a single 10 MB heap (`MEM_SIZE` = 10 x 1024 x 1024). It keeps up to `LIVE` = 512 allocations live, replacing them round-robin, and frees one random live block every `D_FREQ` = 128 requests to create holes. After every request it records the free-list length and the external fragmentation `1 - L/F` (L = largest free block, F = total free bytes). At the first failed `smalloc` it records a snapshot (requests and bytes served so far, free bytes, failing request size, heap utilization).

The allocator has two compile-time switches, so every case is the same code built with different flags:

| Switch | 0 | 1 |
|---|---|---|
| `USE_BEST_FIT` | first-fit | best-fit |
| `USE_MERGE` | `sfree` only inserts the block in address order | `sfree` also calls `merge` to coalesce adjacent free blocks |

`sweep.py` builds each configuration, runs it 5 times (the test seeds `rand()` from the clock, so each run differs) and writes `sweep_results.csv` (one row per run, all 17 required metrics) and `sweep_summary.csv` (means per setting). The tables below are means over 5 runs.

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