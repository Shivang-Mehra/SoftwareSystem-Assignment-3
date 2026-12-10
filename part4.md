## Task 4: Stress testing the allocator (Version 2)

### Method

`allocation_stress_test.c` issues 50,000 random `smalloc` requests against a 16 MB heap. It keeps up to 512 allocations live (`LIVE`), replacing them round-robin, and frees one random live block every 128 requests (`D_FREQ`) to create holes. After each request it records the free-list length and the external fragmentation `1 - L/F` (L = largest free block, F = total free bytes). At the first failed `smalloc` it snapshots the heap.

The allocator has two compile-time switches, so each case is the same code built with different flags:

| Switch | 0 | 1 |
|---|---|---|
| `USE_BEST_FIT` | first-fit | best-fit |
| `USE_MERGE` | `sfree` only inserts the block in address order | `sfree` also calls `merge` to coalesce neighbours |

`sweep.py` builds each configuration, runs it 3 times (the test seeds `rand()` from the clock, so runs differ) and writes per-run and per-setting CSVs. All figures below are means over 3 runs.

### Cases 1 to 3: effect of fit strategy and merging (default parameters)

| Case | Fit | Merge | Runs with a failure | Success (requests) | BTF | Final free-list length | Final ext. fragmentation | Max ext. fragmentation |
|---|---|---|---|---|---|---|---|---|
| 1 | first | off | 3/3 | 84.0% | 7.35 | 5,019 | 0.998 | 0.998 |
| 2 | best | off | 0/3 | 100% | n/a | 2,689 | 0.941 | 0.942 |
| 3a | first | on | 0/3 | 100% | n/a | 96 | 0.067 | 0.152 |
| 3b | best | on | 0/3 | 100% | n/a | 78 | 0.086 | 0.153 |

BTF is only defined when a failure occurs; "n/a" means all 50,000 requests succeeded.

**Merging is the dominant effect.** Without it, freed blocks never rejoin, so the free list grows to thousands of small fragments (2,689 to 5,019 blocks) and fragmentation approaches 1: the largest free block is a tiny fraction of the free memory. With address-ordered merging the list stays under about 100 blocks and fragmentation stays below about 0.15 throughout the run.

**Fragmentation, not exhaustion, caused the Case 1 failures.** At the first failure in Case 1 the mean heap utilization was only 0.49, so about half the heap was free but no single block was large enough for the request. First-fit with no merge served about 7.4 heaps' worth of data before its first failure.

**Best-fit was better than first-fit without merging.** Case 2 never failed and had about half as many free blocks as Case 1 (2,689 vs 5,019). A plausible reason is that first-fit repeatedly splits the large blocks near the head of the list, while best-fit consumes the smallest adequate block and leaves large blocks intact. This experiment does not isolate that mechanism, so it is a hypothesis, not a measured result.

**With merging, first-fit and best-fit are indistinguishable at this sample size.** Best-fit has a shorter final list (78 vs 96) but slightly higher final fragmentation (0.086 vs 0.067), and the maxima are almost identical (0.153 vs 0.152). With 3 runs these differences are within run-to-run variation, so no winner is claimed.

### Case 4: where merge-enabled allocation fails

Using best-fit with merge, one parameter at a time was changed while the others stayed at their defaults.

**`LIVE` (concurrently live allocations)**

| LIVE | Runs with a failure | Success | BTF | Utilization at failure | Final free-list length | Max ext. fragmentation |
|---|---|---|---|---|---|---|
| 512 | 0/3 | 100% | n/a | n/a | 73 | 0.162 |
| 768 | 0/3 | 100% | n/a | n/a | 90 | 0.314 |
| 896 | 0/3 | 100% | n/a | n/a | 108 | 0.530 |
| 1024 | 3/3 | 99.0% | 3.88 | 1.00 | 121 | 0.970 |
| 1280 | 3/3 | 62.7% | 1.00 | 1.00 | 102 | 0.979 |

**`MAX_REQ_SIZE` (largest single request)**

| MAX_REQ_SIZE | Runs with a failure | Success | BTF | Utilization at failure | Final free-list length | Max ext. fragmentation |
|---|---|---|---|---|---|---|
| 32 KB | 0/3 | 100% | n/a | n/a | 109 | 0.162 |
| 48 KB | 0/3 | 100% | n/a | n/a | 110 | 0.454 |
| 64 KB | 3/3 | 93.5% | 1.00 | 1.00 | 126 | 0.967 |
| 96 KB | 3/3 | 48.9% | 1.00 | 1.00 | 126 | 0.967 |

**`D_FREQ` (one random free every D_FREQ requests):** 128, 64, 32 and 16 all gave 0/3 failures and 100% success (final fragmentation 0.07 to 0.09, final free-list length 75 to 102). Lowering `D_FREQ` frees blocks more often, which shrinks the live set, so this sweep reduced the pressure on the heap instead of increasing it. No failure point was found in this range; values above 128 would be needed.

**Breaking point.** Merge-enabled best-fit first fails at `LIVE` = 1024 and at `MAX_REQ_SIZE` = 64 KB. Both coincide with the expected live data reaching the size of the heap: 1,024 live blocks averaging about 16 KB, or 512 blocks averaging about 32 KB, is about 16 MB, which equals `MEM_SIZE`.

**Cause of the failures.** Mean utilization at failure was 1.00 for `LIVE` = 1024 and 1280 and for `MAX_REQ_SIZE` = 96 KB, and 0.997 for `MAX_REQ_SIZE` = 64 KB. The heap was essentially full when the first request failed, so these failures are caused by memory exhaustion, not by fragmentation that merging could have fixed. The high fragmentation values at failure (0.94 to 0.98) should not be read as the cause: when almost no memory is free, F is tiny and `1 - L/F` is large and noisy. The meaningful signal is the trend before the failure point: the maximum fragmentation rises steadily as the heap fills (0.16, 0.31, 0.53 for `LIVE` = 512, 768, 896), showing that merging keeps the free space usable until the heap approaches full.

### Limitations

- **Three runs per setting.** Differences between first-fit and best-fit with merge are within run-to-run variation. More runs would be needed to separate them.
- **Size macro.** In the provided test, `MAX_REQ_SIZE` is defined as `32 * 1024` without parentheses, so `rand() % MAX_REQ_SIZE` evaluates as `(rand() % 32) * 1024`. In Cases 1 to 3 and the `D_FREQ` and `LIVE` sweeps, request sizes are therefore multiples of 1 KB plus 1 byte, not uniformly random. The `MAX_REQ_SIZE` sweep substitutes plain numbers, so those rows use uniformly random sizes. The 32 KB row is the same nominal limit but not the same size distribution as the default rows.
- **Utilization precision.** The test prints utilization to two decimals, and counts allocator headers as used memory, so values of 1.00 mean "at least 0.995".
- **Random seed.** The test seeds from the clock, so exact figures change between runs. Runs were spaced over a second apart so they are not identical.
- **`D_FREQ` range.** The sweep went towards lower pressure, so no failure threshold was found for it.